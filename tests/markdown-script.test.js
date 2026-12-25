const fs = require('fs');
const vm = require('vm');
const assert = require('assert');

const path = require('path');
const scriptPath = process.argv[2] || path.join(__dirname, '..', 'AkelFiles', 'Plugs', 'Scripts', 'Plugs', 'Scripts', 'Markdown.js');
const buf = fs.readFileSync(scriptPath); const source = (buf[0] === 0xFF && buf[1] === 0xFE ? buf.toString('utf16le') : buf.toString('utf8')).replace(/^\uFEFF/, '');

function runAction(action, text, selStart, selEnd, uiNewLine = 2) {
  let doc = text;
  let start = selStart;
  let end = selEnd;
  const api = {
    GetEditWnd: () => 1,
    GetEditReadOnly: () => false,
    GetTextRange: () => doc,
    GetSelStart: () => start,
    GetSelEnd: () => end,
    SetSel: (a, b) => { start = a; end = b; },
    ReplaceSel: (ins) => {
      doc = doc.slice(0, start) + ins + doc.slice(end);
      start = start + ins.length;
      end = start;
    },
    GetEditNewLine: () => uiNewLine,
  };
  const sandbox = {
    AkelPad: api,
    WScript: { Arguments: Object.defineProperty((i) => action, "length", { value: 1 }) },
    String, Number, RegExp, Math, Object, Array, parseInt, isNaN,
  };
  vm.createContext(sandbox);
  vm.runInContext(source, sandbox, { filename: 'Markdown.js' });
  return { text: doc, selStart: start, selEnd: end, selected: doc.slice(start, end) };
}

let r;

r = runAction('bold', 'hello world', 6, 11);
assert.strictEqual(r.text, 'hello **world**');
assert.strictEqual(r.selected, 'world');

r = runAction('bold', 'hello ', 6, 6);
assert.strictEqual(r.text, 'hello **жирный текст**');
assert.strictEqual(r.selected, 'жирный текст');

r = runAction('bold', 'a **b** c', 2, 7);
assert.strictEqual(r.text, 'a b c');
assert.strictEqual(r.selected, 'b');

r = runAction('italic', 'abc', 0, 3);
assert.strictEqual(r.text, '*abc*');
assert.strictEqual(r.selected, 'abc');

r = runAction('code', 'abc', 0, 3);
assert.strictEqual(r.text, '`abc`');

r = runAction('strike', 'abc', 0, 3);
assert.strictEqual(r.text, '~~abc~~');

r = runAction('link', 'сайт', 0, 4);
assert.strictEqual(r.text, '[сайт](https://)');
assert.strictEqual(r.selected, 'https://');

r = runAction('link', '', 0, 0);
assert.strictEqual(r.text, '[текст ссылки](https://)');
assert.strictEqual(r.selected, 'https://');

r = runAction('codeblock', 'x = 1', 0, 5, 2);
assert.strictEqual(r.text, '```\rx = 1\r```');
assert.strictEqual(r.selected, 'x = 1');

r = runAction('codeblock', '', 0, 0, 2);
assert.strictEqual(r.text, '```\rкод\r```');
assert.strictEqual(r.selected, 'код');

r = runAction('h2', 'Заголовок\nтекст', 3, 3);
assert.strictEqual(r.text, '## Заголовок\nтекст');

r = runAction('h2', '## Заголовок\nтекст', 3, 3);
assert.strictEqual(r.text, 'Заголовок\nтекст');

r = runAction('h1', '## Заголовок', 0, 0);
assert.strictEqual(r.text, '# Заголовок');

r = runAction('ul', 'a\r\nb\r\nc', 0, 4, 1);
assert.strictEqual(r.text, '- a\r\n- b\r\nc');

r = runAction('ol', 'a\nb', 0, 3, 2);
assert.strictEqual(r.text, '1. a\n2. b');

r = runAction('quote', 'a\nb', 0, 3, 2);
assert.strictEqual(r.text, '> a\n> b');

r = runAction('ul', '- a\n- b', 0, 7, 2);
assert.strictEqual(r.text, 'a\nb');

r = runAction('table', '', 0, 0, 2);
assert.strictEqual(r.text, '| Заголовок 1 | Заголовок 2 |\r| --- | --- |\r| Текст | Текст |');
assert.strictEqual(r.selected, 'Заголовок 1');

r = runAction('hr', '', 0, 0, 2);
assert.strictEqual(r.text, '---\r');

r = runAction('ol', '1. a\nb', 5, 6, 2);
assert.strictEqual(r.text, '1. a\n2. b');

r = runAction('ol', '1. a\n1. b\n1. c', 0, 14, 2);
assert.strictEqual(r.text, '1. a\n2. b\n3. c');

r = runAction('ol', '1. a\n2. b\nc', 10, 11, 2);
assert.strictEqual(r.text, '1. a\n2. b\n3. c');
console.log('ALL MARKDOWN TESTS PASSED');
