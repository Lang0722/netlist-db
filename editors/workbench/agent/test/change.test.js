const test = require("node:test");
const assert = require("node:assert/strict");
const { spawnSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { changed, countsOf, editsOf, excerptsOf, fitting, joined, placeOf } = require("../change");

const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
test.after(() => fs.rmSync(folder, { recursive: true }));
function differenceOf(old, text, context = 3) {
  const [a, b] = ["a", "b"].map((name) => path.join(folder, name));
  fs.writeFileSync(a, old);
  fs.writeFileSync(b, text);
  return spawnSync("diff", [`-U${context}`, a, b], { encoding: "utf8" }).stdout;
}
// A text as an editor has it: its lines without their ends, and without the mark of its encoding
const inEditor = (text) => {
  const lines = text.replace(/^\ufeff/, "").split(/\r?\n/);
  return { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }), text: lines.join("\n") };
};
// What an editor makes of the changes
function edited(document, edits) {
  const at = (line, column) => {
    assert.ok(column <= document.lineAt(line).text.length);
    return document.text
      .split("\n")
      .slice(0, line)
      .reduce((sum, one) => sum + one.length + 1, column);
  };
  return edits.reduceRight(
    (text, { range: [a, b, c, d], text: now }) =>
      text.slice(0, at(a, b)) + now + text.slice(at(c, d)),
    document.text,
  );
}
const SMALL = [
  ["a\nb\nc\n", "a\nB\nc\n"],
  ["", "a\n"],
  ["a\n", ""],
  ["a\nb", "a\nb\n"],
  ["a\nb\n", "a\nb"],
  ["a\nb", "a\nc"],
  ["a\nb", "x\na\nb"],
  ["a", "a\nb"],
  ["a\r\nb\r\n", "a\r\nc\r\n"],
  ["a\n\n\nb\n", "a\n\nb\n"],
  ["\ufeffa\nb\n", "\ufeffA\nb\n"],
];

test("a difference gives the new text, and the changes in an editor", () => {
  for (const [old, text] of SMALL) {
    for (const context of [0, 1, 3]) {
      const difference = differenceOf(old, text, context);
      const document = inEditor(old);
      assert.deepEqual(
        [changed(old, difference), edited(document, editsOf(document, difference))],
        [text, inEditor(text).text],
        JSON.stringify([old, text, context]),
      );
    }
  }
});

test("many differences, made at random", () => {
  let seed = 7;
  const random = (n) => (seed = (seed * 48271) % 2147483647) % n;
  const words = ["m1 a b c d nch", "* note", "", ".ends", "r1 a b 1k", "+ w=1u", "-- x", "++ y"];
  for (let round = 0; round < 150; round++) {
    const lines = Array.from({ length: random(40) }, () => words[random(words.length)]);
    const next = lines.flatMap(
      (line) =>
        [
          [line],
          [line],
          [line],
          [],
          [words[random(words.length)]],
          [line, words[random(words.length)]],
        ][random(6)],
    );
    const end = () => (random(4) ? "\n" : "");
    const [old, text] = [lines, next].map((all) => (all.length ? all.join("\n") + end() : ""));
    const context = random(4);
    const difference = differenceOf(old, text, context);
    if (old === text) continue;
    const document = inEditor(old);
    assert.deepEqual(
      [changed(old, difference), edited(document, editsOf(document, difference))],
      [text, text],
      JSON.stringify([old, text, context]),
    );
  }
});

test("a difference that does not fit", () => {
  for (const [text, old, now, context] of [
    ["a\nX\nc\n", "a\nb\nc\n", "a\nB\nc\n"],
    ["a\n", "a\nb\nc\nd\ne\nf\n", "a\nb\nc\nd\ne\nF\n", 0],
    ["a\nbc", "a\nb", "a\nc"],
    ["a\nb\nc", "a\nb", "a\nc"],
    ["a\nb", "a\nb\n", "a\nc\n"],
  ]) {
    const difference = differenceOf(old, now, context);
    assert.deepEqual(
      [changed(text, difference), editsOf(inEditor(text), difference)],
      [undefined, undefined],
      text,
    );
  }
  for (const difference of ["", "--- a\n+++ b\n", "@@ -1,2 +1,2 @@\n a\n-b"]) {
    for (const act of [
      () => changed("a\nb\n", difference),
      () => editsOf(inEditor("a\nb\n"), difference),
    ]) {
      assert.throws(act, /difference/);
    }
  }
});

test("in the editor only what is different is replaced, so that the cursor stays where it is", () => {
  const change = (old, text) =>
    editsOf(inEditor(old), differenceOf(old, text)).map(({ range, text: now }) => [
      range.join(" "),
      now,
    ]);
  assert.deepEqual(
    change(
      "* a\nm1 d g s b nch w=1u l=30n\nr1 a b 1k\nr2 b c 1k\nr3 c d 1k\n",
      "* a\nm1 d g s b nch w=2u l=30n\nr1 a b 1k\nr2 b c 1k\nr4 c 0 5k\nr3 c d 1k\n",
    ),
    [
      ["1 17 1 18", "2"],
      ["4 0 4 0", "r4 c 0 5k\n"],
    ],
  );
  // (an editor keeps the line ends as they are)
  assert.deepEqual(change("a\r\nb\r\nc\r\n", "a\nb\nc\n"), []);
  assert.deepEqual(change("* \ud83d\ude00 a\n", "* \ud83d\ude01 a\n"), [
    ["0 2 0 4", "\ud83d\ude01"],
  ]); // (a letter of two halves)
});

test("of a large text only the places that are different are shown", () => {
  const old = Array.from({ length: 5000 }, (_, k) => `r${k} a b 1k\n`);
  const text = [...old];
  [text[699], text[701], text[4000]] = ["* new\n", "", "r4000 a b 2k\nr4000x a b 3k\n"];
  const difference = differenceOf(old.join(""), text.join(""), 1);
  const { was, now, line } = excerptsOf(difference);
  assert.deepEqual([placeOf(difference), line], [699, 2]);
  assert.equal(
    was,
    "* ---------- line 699 ----------\nr698 a b 1k\nr699 a b 1k\nr700 a b 1k\nr701 a b 1k\nr702 a b 1k\n\n* ---------- line 4000 ----------\nr3999 a b 1k\nr4000 a b 1k\nr4001 a b 1k\n",
  );
  assert.equal(
    now,
    "* ---------- line 699 ----------\nr698 a b 1k\n* new\nr700 a b 1k\nr702 a b 1k\n\n* ---------- line 4000 ----------\nr3999 a b 1k\nr4000 a b 2k\nr4000x a b 3k\nr4001 a b 1k\n",
  );
  // when all of it is different, the first lines have to do
  const all = excerptsOf(differenceOf(old.join(""), old.join("").replaceAll("1k", "2k")));
  assert.deepEqual(
    [all.was.split("\n").length, all.now.split("\n").slice(-3)],
    [2004, ["", "* ---------- and 3000 more lines that are different ----------", ""]],
  );
});

const update = (old, text, context) => ({
  type: "update",
  unified_diff: differenceOf(old, text, context),
});

test("several changes of a file are one: from the text before all of them to the last one", () => {
  const deck = (w, more = "") =>
    `* ldo\n.subckt ldo in out\nm1 out g in in pch w=${w} l=180n\n${more}r1 out fb 120k\n.ends\n`;
  const [a, b, c, d] = [deck("50u"), deck("55u"), deck("60u", "* wider for 20 mA\n"), deck("50u")];
  const one = joined([update(a, b), update(b, c)]);
  assert.equal(
    one.unified_diff,
    "@@ -1,5 +1,6 @@\n * ldo\n .subckt ldo in out\n-m1 out g in in pch w=50u l=180n\n+m1 out g in in pch w=60u l=180n\n+* wider for 20 mA\n r1 out fb 120k\n .ends\n",
  );
  assert.deepEqual([changed(a, one.unified_diff), countsOf(one)], [c, [2, 1]]);
  assert.equal(joined([update(a, b), update(b, c), update(c, d)]), undefined); // (it is as it was)
  // a new file, and one that is gone
  assert.deepEqual(joined([{ type: "add", content: a }, update(a, b)]), {
    type: "add",
    content: b,
  });
  assert.equal(
    joined([{ type: "add", content: a }, update(a, b), { type: "delete", content: b }]),
    undefined,
  );
  assert.deepEqual(
    joined([
      { type: "add", content: a },
      { type: "update", unified_diff: "", move_path: "b.sp" },
    ]),
    { type: "add", content: a },
  ); // (it only has another name)
  assert.deepEqual(joined([update(a, b), { type: "delete", content: b }]), {
    type: "delete",
    content: b,
  });
  // somebody else has changed it between two changes: then each of them is told
  const two = joined([update(a, b, 0), update(deck("70u"), deck("80u"), 0)]);
  assert.deepEqual(two.unified_diff.match(/^[-+]m1.*w=\d+u/gm), [
    "-m1 out g in in pch w=50u",
    "+m1 out g in in pch w=55u",
    "-m1 out g in in pch w=70u",
    "+m1 out g in in pch w=80u",
  ]);
});

test("many changes of a file, one after the other, made at random", () => {
  let seed = 11;
  const random = (n) => (seed = (seed * 48271) % 2147483647) % n;
  const words = ["m1 a b c d nch", "* note", "", ".ends", "r1 a b 1k", "+ w=1u", "-- x", "++ y"];
  const other = (text) => {
    const next = text
      .split("\n")
      .slice(0, -1)
      .flatMap((line) =>
        random(5)
          ? [line]
          : [[], [words[random(words.length)]], [line, words[random(words.length)]]][random(3)],
      );
    return next.length ? next.join("\n") + (random(6) ? "\n" : "") : "x\n";
  };
  for (let round = 0; round < 150; round++) {
    const texts = [
      Array.from({ length: 1 + random(40) }, () => `${words[random(words.length)]}\n`).join(""),
    ];
    for (let k = random(5) + 1; k; k--) texts.push(other(texts.at(-1)));
    const all = texts
      .slice(1)
      .flatMap((text, k) => (text === texts[k] ? [] : [update(texts[k], text, random(4))]));
    if (!all.length) continue;
    const one = joined(all);
    const last = texts.at(-1);
    assert.equal(one ? changed(texts[0], one.unified_diff) : texts[0], last, JSON.stringify(texts));
  }
});

test("of a long change the terminal shows the beginning", () => {
  const old = Array.from({ length: 300 }, (_, k) => `r${k} a b 1k\n`);
  const one = update(
    old.join(""),
    old.map((line, k) => (k % 50 === 9 ? line.replace("1k", "2k") : line)).join(""),
  );
  const [part, more] = fitting(one, 20);
  assert.deepEqual(
    [
      fitting(one, 1000),
      part.unified_diff.split("\n").length - 1,
      more,
      countsOf(part),
      countsOf(one),
    ],
    [[one, 0], 18, 8, [2, 2], [6, 6]],
  );
  assert.match(part.unified_diff, /\n@@ -57,7 \+57,7 @@\n/);
  // (it ends in the middle of a place, and the head of that tells so)
  assert.deepEqual(countsOf(fitting(one, 23)[0]), [2, 3]);
  assert.match(fitting(one, 23)[0].unified_diff, /\n@@ -107,4 \+107,3 @@\n[^@]*\n-r109 a b 1k\n$/);
  assert.deepEqual(countsOf(fitting(one, 4)[0]), [0, 0]);
  assert.deepEqual(fitting({ type: "add", content: "a\nb\nc\n" }, 2), [
    { type: "add", content: "a\nb\n" },
    1,
  ]);
});
