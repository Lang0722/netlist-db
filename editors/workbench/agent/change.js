// A change of a text, as a unified difference. The agent sends one with its question whether it may change a file, and again when it
// does. The drawing wants the new text of it, and the editor what is to be replaced. Lines count from 0 here.
const MOST = 2000; // lines of an excerpt

// Its lines in groups, `[{ line, was, now, isSame }]`: from this line on the text has the lines `was`, and they become `now`. `isSame`: they
// stay, they only stand around a change. Each line has its end; only the last one of a text can be without
function partsOf(difference) {
  const parts = [], given = difference.split("\n");
  for (let k = 0; k < given.length; k++) {
    const head = /^@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@/.exec(given[k]);
    if (!head) continue; // (the names of the files)
    let [was, now] = [head[2] ?? 1, head[3] ?? 1].map(Number), line = was ? head[1] - 1 : +head[1], part; // (it takes nothing: then it comes behind that line)
    while (was > 0 || now > 0) {
      const one = given[++k];
      if (one === undefined) throw new Error("the difference is cut off");
      if (one[0] === "\\") continue; // `\ No newline at end of file`
      const isOld = one[0] !== "+", isNew = one[0] !== "-", isSame = isOld && isNew, text = one.slice(1) + ((given[k + 1] || "")[0] === "\\" ? "" : "\n");
      if (!part || part.isSame !== isSame) parts.push((part = { line, was: [], now: [], isSame }));
      if (isOld) { part.was.push(text); line++; was--; }
      if (isNew) { part.now.push(text); now--; }
    }
  }
  if (!parts.length) throw new Error("there is no difference");
  return parts;
}
// The first line that is different
const placeOf = (difference) => partsOf(difference).find(({ isSame }) => !isSame).line;

// The new text; undefined: the difference does not fit the text (which is a newer one). A netlist can have millions of lines: so those
// between the changes are not looked at one by one, only counted
function changed(text, difference) {
  const out = [];
  let [at, line, from] = [0, 0, 0]; // so much of the text is passed: letters, lines. Up to `from` it is in `out`
  for (const { line: start, was, now } of partsOf(difference)) {
    for (; line < start && at < text.length; line++) at = text.indexOf("\n", at) + 1 || text.length;
    const old = was.join(""), end = at + old.length;
    if (line !== start || !text.startsWith(old, at) || (old && !old.endsWith("\n") && end < text.length)) return undefined;
    out.push(text.slice(from, at), now.join(""));
    [at, line, from] = [end, line + was.length, end];
  }
  return out.join("") + text.slice(from);
}

// The same for a text in the editor: what is to be replaced in it, `[{ range: [line, column, last line, column], text }]`. That is only what
// is different, or the cursor would go to the end of it. An editor keeps the line ends of a file apart, and a mark of its encoding at
// the beginning: so they do not count
function editsOf(document, difference) {
  const edits = [];
  for (const { line, was, now } of partsOf(difference)) {
    const [old, text] = [was, now].map((all) => all.join("").replace(/\r\n/g, "\n").slice(line === 0 && (all[0] || "")[0] === "\ufeff" ? 1 : 0)), lines = old.split("\n"), rest = lines.pop(), next = line + lines.length;
    if (next >= document.lineCount || lines.some((one, k) => document.lineAt(line + k).text !== one)) return undefined;
    if (rest && (document.lineAt(next).text !== rest || next < document.lineCount - 1)) return undefined; // (a line without an end is the last one)
    if (old === text) continue;
    const most = Math.min(old.length, text.length), placeAt = (at) => { const above = old.slice(0, at).split("\n"); return [line + above.length - 1, above.at(-1).length]; };
    let [start, end] = [0, 0];
    while (start < most && old[start] === text[start]) start++;
    while (end < most - start && old[old.length - 1 - end] === text[text.length - 1 - end]) end++;
    if (/[\ud800-\udbff]/.test(old[start - 1])) start--; // (a letter that has two halves stays whole)
    if (/[\udc00-\udfff]/.test(old[old.length - end])) end--;
    edits.push({ range: [...placeAt(start), ...placeAt(old.length - end)], text: text.slice(start, text.length - end) });
  }
  return edits;
}

// Only the places where it is different, of a text that is too large to stand beside the new one: `{ was, now, line }`, both texts and
// their first line that is different. Above each place a comment says which line it is
function excerptsOf(difference) {
  const [was, now] = [[], []], both = (text) => { was.push(text); now.push(text); };
  let next, line, more = 0; // (`more`: changed lines that have no room)
  for (const part of partsOf(difference)) {
    const room = MOST - Math.max(was.length, now.length), isFull = room <= 0;
    if (!part.isSame) more += Math.max(0, Math.max(part.was.length, part.now.length) - Math.max(0, room));
    if (isFull) continue;
    if (part.line !== next) both(`${next === undefined ? "" : "\n"}* ---------- line ${part.line + 1} ----------\n`);
    if (!part.isSame) line ??= was.length;
    for (const text of part.was.slice(0, room)) was.push(text);
    for (const text of part.now.slice(0, room)) now.push(text);
    next = part.line + part.was.length;
  }
  if (more) both(`\n* ---------- and ${more} more lines that are different ----------\n`);
  return { was: was.join(""), now: now.join(""), line };
}

module.exports = { changed, editsOf, excerptsOf, placeOf };
