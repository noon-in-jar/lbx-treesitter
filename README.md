# lbx-treesitter

An incremental Tree-sitter grammar for [LBX](https://github.com/noon-in-jar/lbx) 0.1.
It parses C++ with embedded LBX markup in `.lbx` and `.lbxh` files.
The language identifier is `lbx` and the scope is `source.lbx`.

```cpp
auto view = <ui::Panel enabled>
  <!-- Child expressions use C++ syntax -->
  <Text>Hello &amp; welcome!</Text>
  {ready ? <Content /> : <Spinner />}
</ui::Panel>;
```

## Local development

Install Node.js with npm and a C11 compiler. From the repository root run

```sh
npm ci
npx tree-sitter generate
npx tree-sitter build
npx tree-sitter test
npx tree-sitter parse examples/basic.lbx
npx tree-sitter highlight examples/basic.lbx
npm test
```

The lockfile pins Tree-sitter CLI 0.26.9, tree-sitter-cpp 0.23.4 and
tree-sitter-c 0.23.6. The CLI installation downloads its platform binary.
The C and C++ packages supply grammar sources only. Their Node add-ons are
unused. The CLI can warn about unconfigured parser directories when running
locally. It discovers the grammar in the repository root.

`npm test` runs the syntax and highlighting tests, parses both upstream
examples and the valid conformance fixture, and compares incremental
`--edits` trees against fresh parses of edited headers, including ranges
and fields. After changing the grammar, regenerate and commit
`src/parser.c`, `src/grammar.json`, `src/node-types.json` and the generated
headers together. Review corpus changes before accepting them.

## WebAssembly via npm

Configure npm for GitHub Packages once. Enter your GitHub username and
a classic personal access token with `read:packages` when prompted.

```sh
npm login --scope=@noon-in-jar --auth-type=legacy --registry=https://npm.pkg.github.com
npm install @noon-in-jar/lbx-treesitter web-tree-sitter@0.26
```

In a Node.js ES module, load the grammar by its package path.

```js
import { createRequire } from 'node:module';
import { Language, Parser } from 'web-tree-sitter';

const require = createRequire(import.meta.url);
await Parser.init();
const language = await Language.load(
  require.resolve('@noon-in-jar/lbx-treesitter/tree-sitter-lbx.wasm')
);
const parser = new Parser();
parser.setLanguage(language);
const tree = parser.parse('auto view = <Text>Hello</Text>;');
console.log(tree.rootNode.toString());
tree.delete();
parser.delete();
```

For browsers, serve `tree-sitter-lbx.wasm` as a static asset and pass its URL
to `Language.load`. The package also includes `queries/highlights.scm`,
`queries/injections.scm` and `src/node-types.json`.

## Building and publishing

After `npm ci`, run `npm run build:wasm` to compile the checked-in C sources
into `tree-sitter-lbx.wasm`. Run `npm run generate` first if you changed
`grammar.js`. The CLI downloads and caches the WASI SDK on first use.

Run `npm pack` to rebuild the WASM and create a local tarball. To publish
a new patch release from a clean, committed `main` branch, run

```sh
npm version patch
git push origin main --follow-tags
```

[GitHub Actions](https://github.com/noon-in-jar/lbx-treesitter/actions/workflows/publish.yml)
publishes `@noon-in-jar/lbx-treesitter` to GitHub Packages on stable version
tags such as `v0.1.1`. The tag must match `package.json`. The workflow runs
the tests, builds the WASM through `prepack`, and publishes the tarball
using the repository's automatic `GITHUB_TOKEN`. No personal token is
needed for the workflow.

## Native use

Compile the checked-in C sources and link them with a Tree-sitter runtime
supporting language ABI 15. For example, on Linux build a shared library with

```sh
cc -std=c11 -O2 -fPIC -shared -Isrc src/parser.c src/scanner.c -o libtree-sitter-lbx.so
```

Include `bindings/c/tree-sitter-lbx.h` and pass `tree_sitter_lbx()` to
`ts_parser_set_language`. For incremental parsing, apply the edit with
`ts_tree_edit` and pass the edited old tree to the next parse. Node.js,
the LBX compiler and Ladybyte are unnecessary at runtime.

## Neovim usage

Neovim can load the parser and highlighting queries directly through its
built-in Tree-sitter support. These steps were tested on Linux with Neovim
0.13.0. No plugin is required.

From the repository root, build the parser and link it into Neovim's
configuration directory. If you use a custom configuration, check the
directory with `:echo stdpath('config')` and adjust `config` below.

```sh
npm ci
npx tree-sitter build

config="${XDG_CONFIG_HOME:-$HOME/.config}/nvim"
mkdir -p "$config/parser" "$config/queries/lbx"
ln -s "$PWD/parser.so" "$config/parser/lbx.so"
ln -s "$PWD/queries/injections.scm" "$config/queries/lbx/injections.scm"
ln -s "$PWD/queries/highlights.scm" "$config/queries/lbx/highlights.scm"
```

Add the following to your `init.lua` to detect both extensions and start
highlighting when an LBX buffer opens.

```lua
vim.filetype.add({
  extension = { lbx = "lbx", lbxh = "lbx" },
})

vim.api.nvim_create_autocmd("FileType", {
  pattern = "lbx",
  callback = function(args)
    vim.treesitter.start(args.buf, "lbx")
  end,
})
```

Restart Neovim and run `nvim examples/components.lbx` from the repository
root. Check that `:set filetype?` reports `filetype=lbx`. Use `:InspectTree`
to browse the syntax tree or `:Inspect` on a tag to see its highlight captures.

Keep the checkout in place so the links stay valid. After grammar or scanner
changes, run `npm run generate` and `npm run build`, then restart Neovim.
Query-only edits require just a restart.

## Grammar and queries

`grammar.js` extends the pinned C++ grammar at operand positions from
LBX section 4.3. It keeps C++ expressions inside braces, including
initializer lists, lambdas and recursive markup. It also recognizes bracket
and brace digraphs in common array, initializer and block contexts.
Standalone markup at translation-unit start is invalid.

- `lbx_element` has `open`, repeated `child` and `close` fields.
  Opening and self-closing tags expose `name` and repeated `attribute`
  fields. Qualified names can end in a C++ template argument list.
- Attributes have a name and optional value. Boolean attributes omit the
  value. Both quote styles preserve literal backslashes. Embedded attribute
  expressions require a body. Child expressions allow empty or comment-only bodies.
- Fragments, nested elements, markup comments, text and all seven core
  entities retain source ranges. Read the original bytes for whitespace
  and spelling. The parser never decodes entities or normalizes text.
- The separate Ladybyte rules recognize `@style`, `@style scoped`,
  `on:Event` and `bind:property`. They are always available and perform
  no registration or property lowering.
- The parser assumes Ladybyte semantics for `<Style>` and its exact
  `ladybyte::ui::declarative` equivalents, including a leading `::` on
  the namespace. Literal bodies produce an `lbx_css` node. Editors with
  a CSS parser can highlight it through `queries/injections.scm`.
  A leading braced expression still selects C++. Custom names such as
  `app::Style` and template specializations use ordinary LBX children.

`src/scanner.c` retains the C++ raw-string delimiter scanner and its
serialization. LBX text and quoted spans use stateless scanning to preserve
whitespace and comment-like content. The external token order follows
`grammar.js`. The self-contained `queries/highlights.scm` combines the C
and C++ queries, in that order, with LBX captures. Refresh the upstream
sections and scanner when upgrading the grammar dependencies.

## Limits

- This is a tolerant syntax parser. The compiler checks exact tag spelling,
  duplicate attributes, property conflicts, profile restrictions and types.
  Tree-sitter can also accept extra whitespace or comments between tokens.
- The compiler uses a lexical boundary test. This grammar extends selected
  C++ productions, so unusual macro contexts, complex template arguments
  and markup used as part of a larger operator expression can differ.
  Parenthesize markup in those expressions and use aliases for ambiguous
  template arguments. Preprocessor directives follow the upstream C++ grammar.
- Recovery is heuristic. An unfinished element can produce a zero-width
  `lbx_incomplete` closing node before a newline, alongside ordinary
  Tree-sitter errors or missing tokens. If later lines look like valid
  children or quoted text, recovery can include them in the damaged subtree.

## Sources and license

- [LBX specification, reference compiler and fixtures](https://github.com/noon-in-jar/lbx/tree/c25d316fc8270b1434180bb271501b01e619fdc49be27618f5a4240646a1ebb6)
  at `c25d316fc8270b1434180bb271501b01e619fdc49be27618f5a4240646a1ebb6`.
  The examples and `test/fixtures/conformance.lbx` are copied from this revision.
- [tree-sitter-cpp](https://github.com/tree-sitter/tree-sitter-cpp/tree/f41e1a044c8a84ea9fa8577fdd2eab92ec96de02)
  at `f41e1a044c8a84ea9fa8577fdd2eab92ec96de02` (0.23.4).
- [Tree-sitter external scanner documentation](https://tree-sitter.github.io/tree-sitter/creating-parsers/4-external-scanners.html).

MIT. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES).
