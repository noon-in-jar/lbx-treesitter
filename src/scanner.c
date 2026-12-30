#include "tree_sitter/alloc.h"
#include "tree_sitter/parser.h"

#include <assert.h>
#include <string.h>
#include <wctype.h>

enum TokenType { RAW_STRING_DELIMITER, RAW_STRING_CONTENT, LBX_TEXT, LBX_DOUBLE, LBX_SINGLE, LBX_INCOMPLETE,
                 CSS_SHORT, CSS_QUALIFIED, CSS_GLOBAL };

/// The spec limits delimiters to 16 chars
#define MAX_DELIMITER_LENGTH 16

typedef struct {
    uint8_t delimiter_length;
    wchar_t delimiter[MAX_DELIMITER_LENGTH];
} Scanner;

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void reset(Scanner *scanner) {
    scanner->delimiter_length = 0;
    memset(scanner->delimiter, 0, sizeof scanner->delimiter);
}

/// Scan the raw string delimiter in R"delimiter(content)delimiter"
static bool scan_raw_string_delimiter(Scanner *scanner, TSLexer *lexer) {
    if (scanner->delimiter_length > 0) {
        // Closing delimiter: must exactly match the opening delimiter.
        // We already checked this when scanning content, but this is how we
        // know when to stop. We can't stop at ", because R"""hello""" is valid.
        for (int i = 0; i < scanner->delimiter_length; ++i) {
            if (lexer->lookahead != scanner->delimiter[i]) {
                return false;
            }
            advance(lexer);
        }
        reset(scanner);
        return true;
    }

    // Opening delimiter: record the d-char-sequence up to (.
    // d-char is any basic character except parens, backslashes, and spaces.
    for (;;) {
        if (scanner->delimiter_length >= MAX_DELIMITER_LENGTH || lexer->eof(lexer) || lexer->lookahead == '\\' ||
            iswspace(lexer->lookahead)) {
            return false;
        }
        if (lexer->lookahead == '(') {
            // Rather than create a token for an empty delimiter, we fail and
            // let the grammar fall back to a delimiter-less rule.
            return scanner->delimiter_length > 0;
        }
        scanner->delimiter[scanner->delimiter_length++] = lexer->lookahead;
        advance(lexer);
    }
}

/// Scan the raw string content in R"delimiter(content)delimiter"
static bool scan_raw_string_content(Scanner *scanner, TSLexer *lexer) {
    // The progress made through the delimiter since the last ')'.
    // The delimiter may not contain ')' so a single counter suffices.
    for (int delimiter_index = -1;;) {
        // If we hit EOF, consider the content to terminate there.
        // This forms an incomplete raw_string_literal, and models the code
        // well.
        if (lexer->eof(lexer)) {
            lexer->mark_end(lexer);
            return true;
        }

        if (delimiter_index >= 0) {
            if (delimiter_index == scanner->delimiter_length) {
                if (lexer->lookahead == '"') {
                    return true;
                }
                delimiter_index = -1;
            } else {
                if (lexer->lookahead == scanner->delimiter[delimiter_index]) {
                    delimiter_index += 1;
                } else {
                    delimiter_index = -1;
                }
            }
        }

        if (delimiter_index == -1 && lexer->lookahead == ')') {
            // The content doesn't include the )delimiter" part.
            // We must still scan through it, but exclude it from the token.
            lexer->mark_end(lexer);
            delimiter_index = 0;
        }

        advance(lexer);
    }
}

void *tree_sitter_lbx_external_scanner_create() {
    Scanner *scanner = (Scanner *)ts_calloc(1, sizeof(Scanner));
    memset(scanner, 0, sizeof(Scanner));
    return scanner;
}

// Keep whitespace and comment-like text out of the C++ extras lexer.
// If a span runs to EOF, leave lines after the first newline available
// for C++ recovery. Lookahead past mark_end is tracked by Tree-sitter.
static bool scan_span(TSLexer *lexer, enum TokenType type, bool can_close) {
    const int quote = type == LBX_DOUBLE ? '"' : type == LBX_SINGLE ? '\'' : 0;
    bool fallback = false, consumed = false, before_fallback = false;
    lexer->result_symbol = type;
    while (!lexer->eof(lexer)) {
        int c = lexer->lookahead;
        if (c == '&' || (quote ? c == quote : c == '<' || c == '{' || c == '}')) {
            lexer->mark_end(lexer);
            return consumed;
        }
        // In an unterminated attribute, leave a possible /> for the parser.
        if (!fallback && (c == '\n' || (quote && c == '/'))) {
            lexer->mark_end(lexer);
            before_fallback = consumed;
            fallback = true;
        }
        advance(lexer);
        consumed = true;
    }
    // A zero-width recovery token pops one open element. It cannot
    // repeat without reducing the stack, even for nested broken markup.
    if (fallback && !before_fallback && can_close && !quote) {
        lexer->result_symbol = LBX_INCOMPLETE;
        return true;
    }
    return fallback ? before_fallback : consumed;
}

// Look past a candidate closing tag without including it in the CSS range.
static bool scan_css(TSLexer *lexer, enum TokenType type) {
    static const char *const ends[] = {
        "</Style", "</ladybyte::ui::declarative::Style", "</::ladybyte::ui::declarative::Style"
    };
    bool consumed = false;
    while (iswspace(lexer->lookahead)) {
        advance(lexer);
        consumed = true;
    }
    // Let the grammar parse legacy braced C++ bodies.
    if (lexer->lookahead == '{') return false;

    lexer->result_symbol = type;
    while (!lexer->eof(lexer)) {
        int c = lexer->lookahead;
        if (c == '<') {
            lexer->mark_end(lexer);
            const char *end = ends[type - CSS_SHORT];
            while (*end && lexer->lookahead == *end) {
                advance(lexer);
                ++end;
            }
            if (!*end && (lexer->lookahead == '>' || iswspace(lexer->lookahead)))
                return consumed;
        } else {
            advance(lexer);
            if (c == '"' || c == '\'') {
                while (!lexer->eof(lexer)) {
                    int ch = lexer->lookahead;
                    advance(lexer);
                    if (ch == c) break;
                    if (ch == '\\' && !lexer->eof(lexer)) advance(lexer);
                }
            } else if (c == '/' && lexer->lookahead == '*') {
                advance(lexer);
                while (!lexer->eof(lexer)) {
                    int ch = lexer->lookahead;
                    advance(lexer);
                    if (ch == '*' && lexer->lookahead == '/') {
                        advance(lexer);
                        break;
                    }
                }
            }
        }
        consumed = true;
    }
    lexer->mark_end(lexer);
    return consumed;
}

bool tree_sitter_lbx_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
    Scanner *scanner = (Scanner *)payload;

    if (valid_symbols[RAW_STRING_DELIMITER] && valid_symbols[RAW_STRING_CONTENT]) {
        // we're in error recovery
        return false;
    }

    for (int type = CSS_SHORT; type <= CSS_GLOBAL; ++type) {
        if (valid_symbols[type]) return scan_css(lexer, type);
    }

    for (int type = LBX_TEXT; type <= LBX_SINGLE; ++type) {
        if (valid_symbols[type]) return scan_span(lexer, type, valid_symbols[LBX_INCOMPLETE]);
    }

    // No skipping leading whitespace: raw-string grammar is space-sensitive.
    if (valid_symbols[RAW_STRING_DELIMITER]) {
        lexer->result_symbol = RAW_STRING_DELIMITER;
        return scan_raw_string_delimiter(scanner, lexer);
    }

    if (valid_symbols[RAW_STRING_CONTENT]) {
        lexer->result_symbol = RAW_STRING_CONTENT;
        return scan_raw_string_content(scanner, lexer);
    }

    return false;
}

unsigned tree_sitter_lbx_external_scanner_serialize(void *payload, char *buffer) {
    static_assert(MAX_DELIMITER_LENGTH * sizeof(wchar_t) < TREE_SITTER_SERIALIZATION_BUFFER_SIZE,
                  "Serialized delimiter is too long!");

    Scanner *scanner = (Scanner *)payload;
    size_t size = scanner->delimiter_length * sizeof(wchar_t);
    memcpy(buffer, scanner->delimiter, size);
    return (unsigned)size;
}

void tree_sitter_lbx_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
    assert(length % sizeof(wchar_t) == 0 && "Can't decode serialized delimiter!");

    Scanner *scanner = (Scanner *)payload;
    scanner->delimiter_length = length / sizeof(wchar_t);
    if (length > 0) {
        memcpy(&scanner->delimiter[0], buffer, length);
    }
}

void tree_sitter_lbx_external_scanner_destroy(void *payload) {
    Scanner *scanner = (Scanner *)payload;
    ts_free(scanner);
}
