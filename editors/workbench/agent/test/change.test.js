const test = require("node:test");
const assert = require("node:assert/strict");
const { spawnSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { changed, editsOf, excerptsOf, placeOf } = require("../change");

const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
test.after(() => fs.rmSync(folder, { recursive: true }));
function differenceOf(old, text, context = 3) {
  const [a, b] = ["a", "b"].map((name) => path.join(folder, name));
  fs.writeFileSync(a, old);
  fs.writeFileSync(b, text);
  return spawnSync("diff", [`-U${context}`, a, b], { encoding: "utf8" }).stdout;
}
// A text as an editor has it: its lines without their ends, and without the mark of its encoding
const inEditor = (text) => { const lines = text.replace(/^\ufeff/, "").split(/\r?\n/); return { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }), text: lines.join("\n") }; };
// What an editor makes of the changes
function edited(document, edits) {
  const at = (line, column) => { assert.ok(column <= document.lineAt(line).text.length); return document.text.split("\n").slice(0, line).reduce((sum, one) => sum + one.length + 1, column); };
  return edits.reduceRight((text, { range: [a, b, c, d], text: now }) => text.slice(0, at(a, b)) + now + text.slice(at(c, d)), document.text);
}
const SMALL = [["a\nb\nc\n", "a\nB\nc\n"], ["", "a\n"], ["a\n", ""], ["a\nb", "a\nb\n"], ["a\nb\n", "a\nb"], ["a\nb", "a\nc"], ["a\nb", "x\na\nb"], ["a", "a\nb"], ["a\r\nb\r\n", "a\r\nc\r\n"], ["a\n\n\nb\n", "a\n\nb\n"], ["\ufeffa\nb\n", "\ufeffA\nb\n"]];

test("a difference gives the new text, and the changes in an editor", () => {
  for (const [old, text] of SMALL) for (const context of [0, 1, 3]) {
    const difference = differenceOf(old, text, context), document = inEditor(old);
    assert.deepEqual([changed(old, difference), edited(document, editsOf(document, difference))], [text, inEditor(text).text], JSON.stringify([old, text, context]));
  }
});

test("many differences, made at random", () => {
  let seed = 7;
  const random = (n) => (seed = (seed * 48271) % 2147483647) % n, words = ["m1 a b c d nch", "* note", "", ".ends", "r1 a b 1k", "+ w=1u", "-- x", "++ y"];
  for (let round = 0; round < 150; round++) {
    const lines = Array.from({ length: random(40) }, () => words[random(words.length)]), next = lines.flatMap((line) => [[line], [line], [line], [], [words[random(words.length)]], [line, words[random(words.length)]]][random(6)]);
    const end = () => (random(4) ? "\n" : ""), [old, text] = [lines, next].map((all) => (all.length ? all.join("\n") + end() : "")), context = random(4), difference = differenceOf(old, text, context);
    if (old === text) continue;
    const document = inEditor(old);
    assert.deepEqual([changed(old, difference), edited(document, editsOf(document, difference))], [text, text], JSON.stringify([old, text, context]));
  }
});

test("a difference that does not fit", () => {
  for (const [text, old, now, context] of [["a\nX\nc\n", "a\nb\nc\n", "a\nB\nc\n"], ["a\n", "a\nb\nc\nd\ne\nf\n", "a\nb\nc\nd\ne\nF\n", 0], ["a\nbc", "a\nb", "a\nc"], ["a\nb\nc", "a\nb", "a\nc"], ["a\nb", "a\nb\n", "a\nc\n"]]) {
    const difference = differenceOf(old, now, context);
    assert.deepEqual([changed(text, difference), editsOf(inEditor(text), difference)], [undefined, undefined], text);
  }
  for (const difference of ["", "--- a\n+++ b\n", "@@ -1,2 +1,2 @@\n a\n-b"]) for (const act of [() => changed("a\nb\n", difference), () => editsOf(inEditor("a\nb\n"), difference)]) assert.throws(act, /difference/);
});

test("in the editor only what is different is replaced, so that the cursor stays where it is", () => {
  const change = (old, text) => editsOf(inEditor(old), differenceOf(old, text)).map(({ range, text: now }) => [range.join(" "), now]);
  assert.deepEqual(change("* a\nm1 d g s b nch w=1u l=30n\nr1 a b 1k\nr2 b c 1k\nr3 c d 1k\n", "* a\nm1 d g s b nch w=2u l=30n\nr1 a b 1k\nr2 b c 1k\nr4 c 0 5k\nr3 c d 1k\n"), [["1 17 1 18", "2"], ["4 0 4 0", "r4 c 0 5k\n"]]);
  assert.deepEqual(change("a\r\nb\r\nc\r\n", "a\nb\nc\n"), []); // (an editor keeps the line ends as they are)
  assert.deepEqual(change("* \ud83d\ude00 a\n", "* \ud83d\ude01 a\n"), [["0 2 0 4", "\ud83d\ude01"]]); // (a letter of two halves)
});

test("of a large text only the places that are different are shown", () => {
  const old = Array.from({ length: 5000 }, (_, k) => `r${k} a b 1k\n`), text = [...old];
  [text[699], text[701], text[4000]] = ["* new\n", "", "r4000 a b 2k\nr4000x a b 3k\n"];
  const difference = differenceOf(old.join(""), text.join(""), 1), { was, now, line } = excerptsOf(difference);
  assert.deepEqual([placeOf(difference), line], [699, 2]);
  assert.equal(was, "* ---------- line 699 ----------\nr698 a b 1k\nr699 a b 1k\nr700 a b 1k\nr701 a b 1k\nr702 a b 1k\n\n* ---------- line 4000 ----------\nr3999 a b 1k\nr4000 a b 1k\nr4001 a b 1k\n");
  assert.equal(now, "* ---------- line 699 ----------\nr698 a b 1k\n* new\nr700 a b 1k\nr702 a b 1k\n\n* ---------- line 4000 ----------\nr3999 a b 1k\nr4000 a b 2k\nr4000x a b 3k\nr4001 a b 1k\n");
  // when all of it is different, the first lines have to do
  const all = excerptsOf(differenceOf(old.join(""), old.join("").replaceAll("1k", "2k")));
  assert.deepEqual([all.was.split("\n").length, all.now.split("\n").slice(-3)], [2004, ["", "* ---------- and 3000 more lines that are different ----------", ""]]);
});
