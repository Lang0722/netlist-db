// A change that the agent proposes: when the drawing and the text have it, and when no longer. The
// circuit plugin is a stand-in that is as slow as the test wants
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { windowOf, until } = require("../../circuit/test/window");

const pause = () => new Promise((done) => setTimeout(done, 20));
const cursor = { quietly: async (act) => act() };
const CHANGES = {
  "a.sp": { type: "update", unified_diff: "--- a\n+++ b\n@@ -1 +1 @@\n-old text\n+new text\n" },
};

function open(t) {
  const w = windowOf(t);
  const told = [];
  // `told`: what the circuit plugin was told
  const files = { fullOf: () => __filename, textOf: async () => "old text\n" };
  let drawn;
  const circuit = {
    cursor,
    propose: ({ id }) =>
      new Promise((done) => {
        told.push(`draw ${id}`);
        drawn = done;
      }),
    endProposal: (id, isWanted) => void told.push(`end ${id} ${isWanted}`),
    openDraft: async (isIdle) => void told.push(`open ${isIdle}`),
    showText: async () => {},
    columnOfText: async () => 1,
  };
  const texts = require("../texts").textsOf({ circuit, files });
  const view = {
    keepKeys: (act) => {
      told.push("the keyboard stays");
      return act();
    },
  };
  const proposed = require("../proposed").proposedOf({ circuit, files, texts, view });
  const beside = () =>
    w.groups
      .flatMap(({ tabs }) => tabs)
      .filter(({ input }) => input instanceof w.vscode.TabInputTextDiff).length; // changes beside the text
  return {
    w,
    files,
    proposed,
    beside,
    asks: (id) => proposed.asked({ call_id: id, changes: CHANGES }, () => {}),
    draws: () => drawn(),
    says: () => told.splice(0),
  };
}

test("the text comes after the drawing, and both go with the answer", async (t) => {
  const { proposed, beside, asks, draws, says } = open(t);
  const asked = asks("c1");
  assert.deepEqual([says(), beside()], [["draw c1"], 0]);
  draws();
  await asked;
  await until(() => beside() === 1, "the change beside the text");
  proposed.answered("c1", true);
  proposed.answered("other", true); // (the question about a command)
  assert.deepEqual([says(), beside()], [["end c1 true"], 0]);
  proposed.written(__filename);
  await proposed.end();
  assert.deepEqual(says(), ["open false", "the keyboard stays", "open true", "end c1 undefined"]);
  await proposed.end(); // (nothing was asked about)
  assert.deepEqual(says(), ["open true"]);
});

test("an answer, or the end of the turn, before the drawing is there", async (t) => {
  const { proposed, beside, asks, draws, says } = open(t);
  const first = asks("c1");
  proposed.answered("c1", false);
  draws();
  await first;
  await pause();
  assert.deepEqual([says(), beside()], [["draw c1", "end c1 false", "end c1 false"], 0]);
  const second = asks("c2");
  await proposed.end();
  draws();
  await second;
  await pause();
  assert.deepEqual(
    [says(), beside()],
    [
      [
        "draw c2",
        "the keyboard stays",
        "open true",
        "end c1 undefined",
        "end c2 undefined",
        "end c2 undefined",
      ],
      0,
    ],
  );
});

test("a drawing that takes long: the text does not wait for it", async (t) => {
  const { beside, asks } = open(t);
  asks("c1");
  await until(() => beside() === 1, "the change beside the text");
});

test("an answer while the text is on its way", async (t) => {
  const { files, beside } = open(t);
  let read;
  files.textOf = () => new Promise((done) => (read = done));
  const { textsOf } = require("../texts");
  const late = textsOf({ circuit: { cursor, showText: async () => {} }, files });
  const shown = late.show("c1", CHANGES);
  await until(() => read, "the question for the text");
  late.answered("c1", true);
  read("old text\n");
  await shown;
  assert.equal(beside(), 0);
});

test("a text above 50 MB is not compared as a whole: only the parts of it that change stand side by side", async (t) => {
  const { w, files, beside } = open(t);
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "agent-"));
  const file = path.join(folder, "large.sp");
  const told = [];
  t.after(() => fs.rmSync(folder, { recursive: true }));
  fs.writeFileSync(file, "");
  fs.truncateSync(file, 51 * 2 ** 20); // (it takes no room)
  const texts = require("../texts").textsOf({
    circuit: { cursor, showText: async (one) => void told.push(one) },
    files: { ...files, fullOf: () => file, textOf: () => assert.fail("nobody needs its text") },
  });
  await texts.show("c1", {
    "large.sp": {
      type: "update",
      unified_diff: "@@ -700000,2 +700000,2 @@\n .ends\n-old text\n+new text\n",
    },
  });
  assert.deepEqual([told, beside()], [[{ file, line: 700001 }], 1]);
  assert.deepEqual(
    w.documents.map((one) => one.getText().split("\n").slice(0, 3)),
    [
      ["* ---------- line 700000 ----------", ".ends", "old text"],
      ["* ---------- line 700000 ----------", ".ends", "new text"],
    ],
  );
  texts.hide("c1");
  assert.equal(beside(), 0);
});
