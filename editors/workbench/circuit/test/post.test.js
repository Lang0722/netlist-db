// What Virtuoso writes into a file for the user, and several windows that look at it: one of them
// answers. (Most of the time here is spent on waiting, so all of it goes on at once)
const { describe, test } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Post } = require("../post");
const { until } = require("./window");

const pause = (time) => new Promise((done) => setTimeout(done, time));
const wishOf = (cell) =>
  `(("lib" "comp_lib") ("cell" "${cell}") ("view" "schematic") ("way" nil) ("insts" ("m9")) ("nets" nil))\n`;
const netlistOf = (file) =>
  `(("lib" "comp_lib") ("cell" "tb") ("view" "schematic") ("way" nil) ("insts" nil) ("nets" nil) ("top" ("comp_lib" "tb" "schematic")) ("netlist" "${file}"))\n`;

// (Node says once that a file is not there: from then on nothing is missed)
class Watching extends Post {
  look(is) {
    this.isWatching = true;
    return super.look(is);
  }
}
// Windows with these cells, and `turns`: of each window, for a netlist. `shown`: [the number of a
// window, the cell, what it has found]
async function start(t, ...windows) {
  return startWith(t, windows);
}
async function startWith(t, windows, turns = []) {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "post-"));
  const file = path.join(folder, "virtuoso", "wanted");
  const shown = [];
  const posts = windows.map(
    (cells, k) =>
      new Watching(file, async ({ cell, insts, netlist }, isInFront) => {
        if (netlist) {
          return {
            turn: turns[k] ?? (isInFront ? 1 : 2),
            act: async () => void shown.push([k, netlist]),
          };
        }
        return cells.includes(cell)
          ? {
              turn: isInFront ? 0 : 1,
              act: async () => void shown.push([k, cell, `${cell} of ${k}`, insts]),
            }
          : undefined;
      }),
  );
  t.after(() => {
    for (const post of posts) post.dispose();
    fs.rmSync(folder, { recursive: true, force: true });
  });
  await until(() => posts.every(({ isWatching }) => isWatching), "the first look");
  return {
    file,
    posts,
    shown,
    folder,
    write: (text) => fs.writeFileSync(file, text),
    left: () => fs.readdirSync(path.dirname(file)).filter((name) => name !== "first"),
  };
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
    // (Virtuoso takes it away after a while, and says that nobody has answered)
    assert.deepEqual([shown.length, left()], [2, ["wanted"]]);
  });

  test("two windows with the same netlist, and neither was in front: one of them answers", async (t) => {
    const { shown, write, left } = await start(t, ["inv"], ["inv"], ["inv"]);
    write(wishOf("inv"));
    await until(() => shown.length, "the answer");
    await pause(500);
    assert.deepEqual([shown.length, left()], [1, []]);
  });

  test("half of it, something else, and what is there from before", async (t) => {
    const { file, posts, shown, folder, write } = await start(t, ["inv", "amp"]);
    const text = wishOf("inv");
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
    const late = new Post(file, async () => ({
      turn: 0,
      act: async () => void shown.push("from before"),
    }));
    t.after(() => late.dispose());
    await late.begin();
    await pause(1500);
    assert.deepEqual(
      [shown.map((one) => one[1]), fs.statSync(path.join(folder, "virtuoso")).mode & 0o777],
      [["inv", "inv"], 0o700],
    );
  });

  test("the user wants something else while a window waits for the one in front", async (t) => {
    const { shown, write } = await start(t, ["inv", "amp"]);
    write(wishOf("inv"));
    await pause(600);
    write(wishOf("amp"));
    await until(() => shown.length, "the answer");
    await pause(1000);
    assert.deepEqual(
      shown.map(([, cell]) => cell),
      ["amp"],
    );
  });

  test("a netlist: each window can open it, and the one that has an older one of it goes first", async (t) => {
    const { posts, shown, write, left } = await startWith(t, [[], [], []], [undefined, 0]);
    await posts[2].come();
    write(netlistOf("/tmp/a.ckt"));
    await until(() => shown.length, "the answer");
    assert.deepEqual([shown, left()], [[[1, "/tmp/a.ckt"]], []]);
    const other = await start(t, [], [], []);
    await other.posts[2].come();
    other.write(netlistOf("/tmp/b.ckt"));
    await until(() => other.shown.length, "the answer of the one in front");
    await pause(1200);
    assert.deepEqual(other.shown, [[2, "/tmp/b.ckt"]]);
  });

  test("a netlist that was written before a window was there is opened, if somebody can still wait for it", async (t) => {
    const folder = fs.mkdtempSync(path.join(os.tmpdir(), "post-"));
    const file = path.join(folder, "wanted");
    const shown = [];
    const open = () =>
      new Post(file, async ({ netlist }) => ({
        turn: 0,
        act: async () => void shown.push(netlist),
      }));
    t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
    for (const [text, age] of [
      [undefined, 0],
      [wishOf("inv"), 5],
      [netlistOf("/tmp/old.ckt"), 600],
      [netlistOf("/tmp/new.ckt"), 20],
    ]) {
      if (text) {
        fs.writeFileSync(file, text);
        fs.utimesSync(file, new Date(), new Date(Date.now() - age * 1000));
      }
      const post = open();
      t.after(() => post.dispose());
      await post.begin();
    }
    assert.deepEqual([shown, fs.existsSync(file)], [["/tmp/new.ckt"], false]);
  });
});
