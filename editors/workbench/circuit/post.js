// What the user asks for in Virtuoso, with the entry in the menu of a right click there or with the
// button: Virtuoso writes it into a file (virtuoso.il, CwbSpread). All windows of this program look
// at the same file, and one of them answers: the one that suits it best (back.js), and among equal
// ones the one that was in front last. It takes the file away: so the others see that it is done,
// and Virtuoso too.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const { valueOf } = require("./virtuoso");

const LOOK = 300;
// milliseconds: from one look at the file to the next, and how long a window leaves it to one that
// suits it better
const WAIT = 800;
// milliseconds: Virtuoso takes away what nobody has read after a minute, unless it has ended
const YOUNG = 120000;

const read = (file) => fs.promises.readFile(file, "utf8").catch(() => "");
function wishIn(text) {
  try {
    return Object.fromEntries(valueOf(text));
  } catch {
    return undefined;
  } // (half of it: the rest is there at the next look)
}

class Post {
  // `find(wish, isInFront)`: what this window can do for it, `{ turn, act }`, or undefined. The
  // window with the lowest `turn` acts
  constructor(file, find) {
    Object.assign(this, {
      file,
      find,
      first: path.join(path.dirname(file), "first"),
      own: crypto.randomUUID(),
    });
    try {
      fs.mkdirSync(path.dirname(file), { recursive: true, mode: 0o700 });
    } catch {} // (the disk is full: then Virtuoso cannot write either, and says so)
    this.look = this.look.bind(this);
    // (this tells of what comes from now on)
    fs.watchFile(file, { interval: LOOK, persistent: false }, this.look);
  }
  dispose() {
    fs.unwatchFile(this.file, this.look);
  }
  // This window has come to the front
  come() {
    return fs.promises.writeFile(this.first, this.own).catch(() => {});
  }

  // What is there from before. A right click was about what was open then. But a netlist that
  // nobody was there for is wanted still: Virtuoso has started this program for it
  async begin() {
    const { mtimeMs = 0 } = await fs.promises.stat(this.file).catch(() => ({}));
    const wish = wishIn(await read(this.file));
    if (wish && wish.netlist && Date.now() - mtimeMs < YOUNG) await this.look({ mtimeMs });
  }

  async look({ mtimeMs }) {
    const text = mtimeMs ? await read(this.file) : "";
    const wish = text && wishIn(text);
    const found = wish && (await this.find(wish, (await read(this.first)) === this.own));
    if (!found) return;
    if (found.turn) await new Promise((done) => setTimeout(done, found.turn * WAIT));
    // (somebody has it, or something else is wanted by now)
    if ((await read(this.file)) !== text) return;
    const taken = `${this.file}-${this.own}`;
    try {
      await fs.promises.rename(this.file, taken);
    } catch {
      return;
    } // (this works in one window only)
    await fs.promises.rm(taken).catch(() => {});
    await found.act();
  }
}

module.exports = { Post };
