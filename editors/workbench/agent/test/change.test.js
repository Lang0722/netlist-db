const test = require("node:test");
const assert = require("node:assert/strict");
const { spawnSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { changed, reversed } = require("../change");

const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
test.after(() => fs.rmSync(folder, { recursive: true }));
function differenceOf(old, text, context = 3) {
  const [a, b] = ["a", "b"].map((name) => path.join(folder, name));
  fs.writeFileSync(a, old);
  fs.writeFileSync(b, text);
  return spawnSync("diff", [`-U${context}`, a, b], { encoding: "utf8" }).stdout;
}

test("a difference gives the new text", () => {
  for (const [old, text] of [["a\nb\nc\n", "a\nB\nc\n"], ["", "a\n"], ["a\n", ""], ["a\nb", "a\nb\n"], ["a\nb\n", "a\nb"], ["a\nb", "a\nc"], ["a\nb", "x\na\nb"], ["a", "a\nb"], ["a\r\nb\r\n", "a\r\nc\r\n"], ["a\n\n\nb\n", "a\n\nb\n"]]) for (const context of [0, 1, 3]) {
    const difference = differenceOf(old, text, context);
    assert.equal(changed(old, difference), text, JSON.stringify([old, text, context]));
    assert.equal(changed(text, reversed(difference)), old, JSON.stringify([text, old, context]));
  }
});

test("many differences, made at random", () => {
  let seed = 7;
  const random = (n) => (seed = (seed * 48271) % 2147483647) % n, words = ["m1 a b c d nch", "* note", "", ".ends", "r1 a b 1k", "+ w=1u", "-- x", "++ y"];
  for (let round = 0; round < 150; round++) {
    const lines = Array.from({ length: random(40) }, () => words[random(words.length)]), next = lines.flatMap((line) => [[line], [line], [line], [], [words[random(words.length)]], [line, words[random(words.length)]]][random(6)]);
    const end = () => (random(4) ? "\n" : ""), [old, text] = [lines, next].map((all) => (all.length ? all.join("\n") + end() : "")), context = random(4), difference = differenceOf(old, text, context);
    assert.equal(changed(old, difference), text, JSON.stringify([old, text, context]));
    assert.equal(changed(text, reversed(difference)), old, JSON.stringify([text, old, context]));
  }
});

test("a difference that does not fit", () => {
  assert.equal(changed("a\nX\nc\n", differenceOf("a\nb\nc\n", "a\nB\nc\n")), undefined);
  assert.equal(changed("a\n", differenceOf("a\nb\nc\nd\ne\nf\n", "a\nb\nc\nd\ne\nF\n", 0)), undefined);
});
