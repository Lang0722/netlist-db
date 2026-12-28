// What the user asks for in Virtuoso, with the entry in the menu of a right click there: Virtuoso writes it into a file (virtuoso.il,
// CwbSend). All windows of this program look at the same file, and one of them answers: the one that was in front last, if its
// netlist has that schematic, and otherwise another one. It takes the file away: so the others see that it is done, and Virtuoso too.
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const { valueOf } = require("./virtuoso");

const LOOK = 300, WAIT = 800; // milliseconds: from one look at the file to the next, and how long the other windows leave it to the first

const read = (file) => fs.promises.readFile(file, "utf8").catch(() => "");
function wishIn(text) {
  try { return Object.fromEntries(valueOf(text)); } catch (_) { return undefined; } // (half of it: the rest is there at the next look)
}

class Post {
  // `find(wish)`: what this window has of it, or undefined; `show(found, wish)`
  constructor(file, { find, show }) {
    Object.assign(this, { file, first: path.join(path.dirname(file), "first"), own: crypto.randomUUID(), find, show });
    try { fs.mkdirSync(path.dirname(file), { recursive: true, mode: 0o700 }); } catch (_) {} // (the disk is full: then Virtuoso cannot write either, and says so)
    this.look = this.look.bind(this);
    fs.watchFile(file, { interval: LOOK, persistent: false }, this.look); // (what is in it from before is not wanted any more)
  }
  dispose() { fs.unwatchFile(this.file, this.look); }
  // This window has come to the front
  come() { return fs.promises.writeFile(this.first, this.own).catch(() => {}); }

  async look({ mtimeMs }) {
    const text = mtimeMs ? await read(this.file) : "", wish = text && wishIn(text), found = wish && (await this.find(wish));
    if (!found) return;
    if ((await read(this.first)) !== this.own) await new Promise((done) => setTimeout(done, WAIT));
    if ((await read(this.file)) !== text) return; // (somebody has it, or something else is wanted by now)
    const taken = `${this.file}-${this.own}`;
    try { await fs.promises.rename(this.file, taken); } catch (_) { return; } // (this works in one window only)
    await fs.promises.rm(taken).catch(() => {});
    await this.show(found, wish);
  }
}

module.exports = { Post };
