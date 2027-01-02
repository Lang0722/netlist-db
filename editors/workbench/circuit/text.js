// What the text of a netlist says at a line: the cell that holds it, the element that stands there,
// the word under the cursor, and where nets are named. It is read from the text itself, so it is
// also right after changes that are not saved. Lines count from 0, as in VS Code; `line` in an
// answer counts from 1, as in the netlist. A range is `[line, column, last line, column]`.

const START = /^\s*\.(?:subckt|macro)\b/i;
const END = /^\s*\.(?:ends|eom)\b/i;
const NAME = /[^\s'"=(),]+/;
const isNothing = (text) => /^\s*([*$].*)?$/.test(text); // an empty line or a comment

// The name behind `.subckt`, which can be in the next line
function nameAt(document, k) {
  const [, rest] = /^\s*\.\w+(.*)$/.exec(document.lineAt(k).text);
  const here = NAME.exec(rest);
  if (here && here[0][0] !== "$") return here[0];
  const next = k + 1 < document.lineCount && /^\s*\+(.*)$/.exec(document.lineAt(k + 1).text);
  const there = next && NAME.exec(next[1]);
  return there ? there[0] : undefined;
}

// The comments above a cell belong to it: a netlister writes its library and its name there. (But
// the first line is the title)
function headOf(document, k) {
  for (let n = k; k > 0 && n < Math.min(k + 40, document.lineCount); n++) {
    const { text } = document.lineAt(n);
    if (START.test(text)) return n;
    if (!isNothing(text)) break;
  }
  return k;
}

// The cell whose text holds the line: `{ name, line }`; undefined at the top level. `from`: a line
// above, if that is known to be in none
function cellAt(document, at, from = 0) {
  const k = headOf(document, at);
  let inner = 0; // cells that ended below: they were defined inside of this one, or before the line
  for (let n = k; n >= from; n--) {
    const text = document.lineAt(n).text;
    if (!/^\s*\./.test(text)) continue;
    if (END.test(text)) inner += n < k;
    else if (START.test(text) && inner-- === 0) return { name: nameAt(document, n), line: n + 1 };
    if (inner < 0) inner = 0;
  }
  return undefined;
}

// The first line of a statement: `+` goes on with the line above, also behind comments, and so does
// `\` at its end
function startOf(document, k) {
  for (;;) {
    let above = k - 1;
    if (/^\s*\+/.test(document.lineAt(k).text)) {
      while (above > 0 && isNothing(document.lineAt(above).text)) above--;
    } else if (
      above < 0 ||
      !/\\\s*$/.test(document.lineAt(above).text) ||
      isNothing(document.lineAt(above).text)
    ) {
      return k;
    }
    if (above < 0) return k;
    k = above;
  }
}

// The last line of the statement that begins at line `k`
function endOf(document, k) {
  let end = k;
  for (let n = k + 1; n < document.lineCount; n++) {
    const { text } = document.lineAt(n);
    if (/^\s*\+/.test(text) || (n === end + 1 && /\\\s*$/.test(document.lineAt(end).text))) end = n;
    else if (!isNothing(text)) break;
  }
  return end;
}
function rangeOf(document, k) {
  const end = endOf(document, k);
  return [k, 0, end, document.lineAt(end).text.length];
}

// The element whose text holds the line: `{ name, line }`
function elementAt(document, k) {
  const start = startOf(document, k);
  const name = /^\s*([a-z][^\s'"=(),]*)/i.exec(document.lineAt(start).text);
  return name ? { name: name[1], line: start + 1 } : undefined;
}

function wordAt(document, { line, character }) {
  const { text } = document.lineAt(line);
  const isEnd = (c) => c === undefined || /[\s'"=(),]/.test(c);
  let [from, to] = [character, character];
  while (!isEnd(text[from - 1])) from--;
  while (!isEnd(text[to])) to++;
  return text.slice(from, to);
}

// Where one of `nets` (a set, in lower case) is named in the statement that begins at line `k`, an
// element or the head of a cell. `most`: so many of its words are nets, and those behind them are
// something else. What stands in quotes or beside a `=` is a value
const GROUND = /^(0|gnd!?|ground)$/; // (one net, whatever it is called)
function netsAt(document, k, nets, most = Infinity) {
  const found = [];
  const end = endOf(document, k);
  const hasGround = [...nets].some((net) => GROUND.test(net));
  const blank = (part) => " ".repeat(part.length);
  // the words before the first net: the name of the element, or `.subckt` and that of the cell
  let own = START.test(document.lineAt(k).text) ? 2 : 1;
  for (let n = k; n <= end; n++) {
    const { text } = document.lineAt(n);
    const words = isNothing(text)
      ? ""
      : text.replace(/^\s*\+/, blank).replace(/'[^']*'|"[^"]*"|\s\$.*$/g, blank);
    for (const { 0: word, index } of words.matchAll(/[^\s'"=(),]+/g)) {
      if (own-- > 0) continue;
      if (most-- <= 0) return found;
      const name = word.toLowerCase();
      const to = index + word.length;
      if (
        (nets.has(name) || (hasGround && GROUND.test(name))) &&
        !/^\s*=/.test(words.slice(to)) &&
        !/=\s*$/.test(words.slice(0, index))
      ) {
        found.push([n, index, n, to]);
      }
    }
  }
  return found;
}

// All cells in the text, in their order: `[{ name, line }]`. One that is defined in a cell has both
// names, as the engine writes it: `outer>inner`. (Line by line: VS Code has no text as a whole, and
// makes one if it is asked)
function cellsIn(document) {
  const all = [];
  const around = [];
  for (let k = 0; k < document.lineCount; k++) {
    const { text } = document.lineAt(k);
    const name = START.test(text) && nameAt(document, k);
    if (END.test(text)) around.pop();
    else if (name) all.push({ name: around.push(name) && around.join(">"), line: k + 1 });
  }
  return all;
}

module.exports = { cellAt, elementAt, rangeOf, netsAt, wordAt, cellsIn };
