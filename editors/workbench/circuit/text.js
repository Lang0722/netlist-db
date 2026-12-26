// What the text of a netlist says at a line: the cell that holds it, the element that stands there, and the word under
// the cursor. It is read from the text itself, so it is also right after changes that are not saved. Lines count from 0,
// as in VS Code; `line` in an answer counts from 1, as in the netlist.

const START = /^\s*\.(?:subckt|macro)\b/i, END = /^\s*\.(?:ends|eom)\b/i, NAME = /[^\s'"=(),]+/;
const isNothing = (text) => /^\s*([*$].*)?$/.test(text); // an empty line or a comment

// The name behind `.subckt`, which can be in the next line
function nameAt(document, k) {
  const [, rest] = /^\s*\.\w+(.*)$/.exec(document.lineAt(k).text), here = NAME.exec(rest);
  if (here && here[0][0] !== "$") return here[0];
  const next = k + 1 < document.lineCount && /^\s*\+(.*)$/.exec(document.lineAt(k + 1).text), there = next && NAME.exec(next[1]);
  return there ? there[0] : undefined;
}

// The comments above a cell belong to it: a netlister writes its library and its name there. (But the first line is the title)
function headOf(document, k) {
  for (let n = k; k > 0 && n < Math.min(k + 40, document.lineCount); n++) {
    const { text } = document.lineAt(n);
    if (START.test(text)) return n;
    if (!isNothing(text)) break;
  }
  return k;
}

// The cell whose text holds the line: `{ name, line }`; undefined at the top level
function cellAt(document, at) {
  const k = headOf(document, at);
  let inner = 0; // cells that ended below: they were defined inside of this one, or before the line
  for (let n = k; n >= 0; n--) {
    const text = document.lineAt(n).text;
    if (!/^\s*\./.test(text)) continue;
    if (END.test(text)) inner += n < k;
    else if (START.test(text) && inner-- === 0) return { name: nameAt(document, n), line: n + 1 };
    if (inner < 0) inner = 0;
  }
  return undefined;
}

// The first line of a statement: `+` goes on with the line above, also behind comments, and so does `\` at its end
function startOf(document, k) {
  for (;;) {
    let above = k - 1;
    if (/^\s*\+/.test(document.lineAt(k).text)) while (above > 0 && isNothing(document.lineAt(above).text)) above--;
    else if (above < 0 || !/\\\s*$/.test(document.lineAt(above).text) || isNothing(document.lineAt(above).text)) return k;
    if (above < 0) return k;
    k = above;
  }
}

// The element whose text holds the line: `{ name, line }`
function elementAt(document, k) {
  const start = startOf(document, k), name = /^\s*([a-z][^\s'"=(),]*)/i.exec(document.lineAt(start).text);
  return name ? { name: name[1], line: start + 1 } : undefined;
}

function wordAt(document, { line, character }) {
  const { text } = document.lineAt(line), isEnd = (c) => c === undefined || /[\s'"=(),]/.test(c);
  let [from, to] = [character, character];
  while (!isEnd(text[from - 1])) from--;
  while (!isEnd(text[to])) to++;
  return text.slice(from, to);
}

// All cells in the text, in their order: `[{ name, line }]`
function cellsIn(document) {
  const text = document.getText(), all = [], find = /^[ \t]*\.(?:subckt|macro)\b/gim;
  while (find.exec(text)) {
    const { line } = document.positionAt(find.lastIndex), name = nameAt(document, line);
    if (name) all.push({ name, line: line + 1 });
  }
  return all;
}

module.exports = { cellAt, elementAt, wordAt, cellsIn };
