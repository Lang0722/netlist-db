// What Virtuoso writes into a file for the user, and several windows that look at it: one of them answers. (Most of the time here is
// spent on waiting, so all of it goes on at once)
const { describe, test } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Post } = require("../post");
const { until } = require("./window");

const pause = (time) => new Promise((done) => setTimeout(done, time)), wishOf = (cell) => `(("lib" "comp_lib") ("cell" "${cell}") ("view" "schematic") ("way" nil) ("insts" ("m9")) ("nets" nil))\n`;

// (Node says once that a file is not there: from then on nothing is missed)
class Watching extends Post { look(is) { this.isWatching = true; return super.look(is); } }
// Windows with these cells. `shown`: [the number of a window, the cell, what it has found]
async function start(t, ...windows) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "post-")), file = path.join(folder, "virtuoso", "wanted"), shown = [];
  const posts = windows.map((cells, k) => new Watching(file, { find: async ({ cell }) => (cells.includes(cell) ? `${cell} of ${k}` : undefined), show: async (found, { cell, insts }) => void shown.push([k, cell, found, insts]) }));
  t.after(() => { for (const post of posts) post.dispose(); fs.rmSync(folder, { recursive: true, force: true }); });
  await until(() => posts.every(({ isWatching }) => isWatching), "the first look");
  return { file, posts, shown, folder, write: (text) => fs.writeFileSync(file, text), left: () => fs.readdirSync(path.dirname(file)).filter((name) => name !== "first") };
}

describe("the file", { concurrency: true }, () => {
  test("the window that was in front last answers, if it has that schematic", async (t) => {
    const { posts, shown, write, left } = await start(t, ["inv", "amp"], ["inv"], ["bias"]);
    await posts[1].come();
    write(wishOf("inv"));
    await until(() => shown.length, "the answer");
    assert.deepEqual([shown, left()], [[[1, "inv", "inv of 1", ["m9"]]], []]);
    await pause(1500); // (the others would have come by now)
    assert.equal(shown.length, 1);
    write(wishOf("amp")); // the one in front does not have it
    await until(() => shown.length > 1, "the answer of the other one");
    assert.deepEqual([shown[1], left()], [[0, "amp", "amp of 0", ["m9"]], []]);
    write(wishOf("none"));
    await pause(1500);
    assert.deepEqual([shown.length, left()], [2, ["wanted"]]); // (Virtuoso takes it away after a while, and says that nobody has answered)
  });

  test("two windows with the same netlist, and neither was in front: one of them answers", async (t) => {
    const { shown, write, left } = await start(t, ["inv"], ["inv"], ["inv"]);
    write(wishOf("inv"));
    await until(() => shown.length, "the answer");
    await pause(500);
    assert.deepEqual([shown.length, left()], [1, []]);
  });

  test("half of it, something else, and what is there from before", async (t) => {
    const { file, posts, shown, folder, write } = await start(t, ["inv", "amp"]), text = wishOf("inv");
    await posts[0].come();
    for (const part of [text.slice(0, 40), "nil\n", "(1 2)\n", "\n"]) {
      write(part);
      await pause(400);
    }
    assert.deepEqual([shown, fs.existsSync(file)], [[], true]);
    write(text);
    await until(() => shown.length, "the rest of it");
    // the same is asked for again, and then something else before that is shown
    write(text);
    await until(() => shown.length > 1, "the same again");
    await posts[0].dispose();
    write(wishOf("amp"));
    const late = new Post(file, { find: async () => true, show: async () => void shown.push("from before") });
    t.after(() => late.dispose());
    await pause(1500);
    assert.deepEqual([shown.map((one) => one[1]), fs.statSync(path.join(folder, "virtuoso")).mode & 0o777], [["inv", "inv"], 0o700]);
  });

  test("the user wants something else while a window waits for the one in front", async (t) => {
    const { shown, write } = await start(t, ["inv", "amp"]);
    write(wishOf("inv"));
    await pause(600);
    write(wishOf("amp"));
    await until(() => shown.length, "the answer");
    await pause(1000);
    assert.deepEqual(shown.map(([, cell]) => cell), ["amp"]);
  });
});
