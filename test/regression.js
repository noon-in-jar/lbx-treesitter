const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

function parse(...args) {
  return execFileSync('tree-sitter', ['parse', ...args], {encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe']});
}

parse('-q', 'examples/basic.lbx', 'examples/components.lbx', 'test/fixtures/conformance.lbx');

// The CLI applies --edits to the old tree before reparsing. Compare fields
// and byte positions as well as node kinds, including a raw-string edit.
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'lbx-'));
try {
  const file = path.join(dir, 'edit.lbxh');
  const source = 'auto x = <Box title="Hi">{R"tag(<X/>)tag"}<A /><Style>.a { color: red }</Style><Style<T> /></Box>;\n';
  for (const [before, after] of [
    ['<X/>', '})tagX"'],
    ['red', 'blue /* </Style> */'],
    ['.a { color: red }', '{sheet}'],
    ['Hi', 'Welcome &amp; hello'],
    ['<A />', '<><B />{value}</>'],
  ]) {
    fs.writeFileSync(file, source);
    const edit = [source.indexOf(before), before.length, after].join(' ');
    const incremental = parse(file, '--edits', edit);
    fs.writeFileSync(file, source.replace(before, after));
    const fresh = parse(file);
    assert.match(fresh, /lbx_element/);
    assert.equal(incremental, fresh);
  }
} finally {
  fs.rmSync(dir, {recursive: true});
}
console.log('Examples, conformance fixture and incremental edits passed.');
