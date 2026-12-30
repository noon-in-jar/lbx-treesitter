const cpp = require('tree-sitter-cpp/grammar');

// Extend only operand positions from section 4.3. Walk the selected upstream
// productions so their precedence, aliases and C++ alternatives stay intact.
const operands = ($, rule) => extend($, rule, true);
const brackets = ($, rule) => extend($, rule, false);
const digraphs = {'[': '<:', ']': ':>', '{': '<%', '}': '%>'};

function extend($, rule, allowMarkup) {
  if (rule.type === 'STRING' && digraphs[rule.value])
    return choice(rule.value, alias(digraphs[rule.value], rule.value));
  if (allowMarkup && rule.type === 'SYMBOL' && rule.name === 'expression')
    return choice($.expression, $._lbx_markup);
  if (rule.type === 'FIELD' && ['condition', 'left'].includes(rule.name))
    return rule;
  if (rule.members)
    return {...rule, members: rule.members.map(member => extend($, member, allowMarkup))};
  if (rule.content && typeof rule.content === 'object')
    return {...rule, content: extend($, rule.content, allowMarkup)};
  return rule;
}

const identifier = /[a-zA-Z_][a-zA-Z_0-9]*/;
const tag = /(::)?[a-zA-Z_][a-zA-Z_0-9]*(::[a-zA-Z_][a-zA-Z_0-9]*)*/;

// Optional Ladybyte syntax. Runtime and profile validation belong to LBX.
const styles = ['Style', 'ladybyte::ui::declarative::Style', '::ladybyte::ui::declarative::Style'];
const styleStart = ($, name) => seq('<',
  field('name', alias(token.immediate(name), $.lbx_tag_name)),
  repeat(field('attribute', $.lbx_attribute)));

const profile = {
  _top_level_item: ($, original) => choice(original, $.ladybyte_style),
  _non_case_statement: ($, original) => choice(original, $.ladybyte_style),
  ladybyte_style: $ => seq('@style', optional('scoped'), $.string_literal, ';'),
  lbx_attribute_name: _ => choice(identifier, /(on|bind):[a-zA-Z_][a-zA-Z_0-9]*/),
};

module.exports = grammar(cpp, {
  name: 'lbx',
  externals: ($, original) => [...original, $.lbx_text, $._lbx_double, $._lbx_single, $.lbx_incomplete,
    $._css_short, $._css_qualified, $._css_global],
  conflicts: ($, original) => [...original, [$.assignment_expression, $.lambda_capture_initializer]],
  rules: {
    ...profile,
    array_declarator: brackets,
    subscript_argument_list: brackets,
    // A block starts at a permitted boundary. Later statements after
    // semicolons still require an explicit operand context.
    compound_statement: $ => prec(-1, seq(
      choice('{', alias('<%', '{')),
      optional(alias($._lbx_statement, $.expression_statement)),
      repeat($._block_item),
      choice('}', alias('%>', '}')),
    )),
    _lbx_statement: $ => seq($._lbx_markup, ';'),
    field_declaration: operands,
    optional_parameter_declaration: operands,
    condition_declaration: operands,
    condition_clause: operands,
    lambda_capture_initializer: operands,
    _assignment_expression_lhs: ($, original) => choice(original, seq(
      field('left', $.expression), field('operator', '='), field('right', $._lbx_markup),
    )),
    init_declarator: operands,
    return_statement: operands,
    co_return_statement: operands,
    co_yield_statement: operands,
    throw_statement: operands,
    conditional_expression: operands,
    comma_expression: operands,
    argument_list: operands,
    parenthesized_expression: operands,
    initializer_list: operands,
    assignment_expression: ($, original) => choice(original, seq(
      field('left', $._assignment_left_expression),
      field('operator', '='), field('right', $._lbx_markup),
    )),

    _lbx_markup: $ => choice($.lbx_element, $.lbx_self_closing_element, $.lbx_fragment),
    lbx_element: $ => choice(
      ...[$._css_short, $._css_qualified, $._css_global].map((css, i) => seq(
        field('open', alias($['_style_open_' + i], $.lbx_opening_tag)),
        optional(choice(field('child', alias(css, $.lbx_css)),
          seq(field('child', $.lbx_expression), repeat(field('child', $._lbx_child))))),
        field('close', $.lbx_closing_tag),
      )),
      $._ordinary_element,
    ),
    ...Object.fromEntries(styles.map((name, i) =>
      ['_style_open_' + i, $ => seq(styleStart($, name), '>')])),
    _ordinary_element: $ => seq(
      field('open', $.lbx_opening_tag),
      repeat(field('child', $._lbx_child)),
      field('close', choice($.lbx_closing_tag, $.lbx_incomplete)),
    ),
    _lbx_start: $ => seq('<', field('name', $.lbx_tag_name),
      repeat(field('attribute', $.lbx_attribute))),
    lbx_opening_tag: $ => seq($._lbx_start, '>'),
    lbx_self_closing_element: $ => seq(choice($._lbx_start, ...styles.map(name => styleStart($, name))), '/>'),
    lbx_closing_tag: $ => seq('</', field('name', choice($.lbx_tag_name,      ...styles.map(name => alias(token.immediate(name), $.lbx_tag_name)))), '>'),
    lbx_tag_name: $ => choice(
      seq(token.immediate(tag), optional($.template_argument_list)),
      // A template specialization is an ordinary component even for Style.
      seq(choice(...styles.map(name => token.immediate(name))), $.template_argument_list),
    ),
    lbx_fragment: $ => seq('<>', repeat(field('child', $._lbx_child)), '</>'),

    lbx_attribute: $ => seq(field('name', $.lbx_attribute_name),
      optional(seq('=', field('value', $.lbx_attribute_value)))),
    lbx_attribute_value: $ => choice($.lbx_quoted_string,
      alias($._lbx_required_expression, $.lbx_expression)),
    _lbx_required_expression: $ => seq('{', field('expression', $._lbx_body), '}'),
    lbx_quoted_string: $ => choice(
      seq('"', repeat(choice($._lbx_double, $.lbx_entity)), '"'),
      seq("'", repeat(choice($._lbx_single, $.lbx_entity)), "'"),
    ),
    _lbx_child: $ => choice($._lbx_markup, $.lbx_text, $.lbx_entity,
      $.lbx_comment, $.lbx_expression),
    lbx_expression: $ => seq('{', optional(field('expression', $._lbx_body)), '}'),
    _lbx_body: $ => choice(
      $.expression, $.comma_expression, $.initializer_list, $._lbx_markup,
    ),
    lbx_entity: _ => /&(lt|gt|amp|quot|apos|#123|#125);/,
    lbx_comment: _ => /<!--([^-]|-+[^->])*-+->/,
  },
});
