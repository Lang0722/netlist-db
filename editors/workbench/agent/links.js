// Where a word of the terminal leads: to a line of a file, or to a place in the drawing (names.js).
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");

function linksOf({ circuit, files, names, view }) {
  let looks = 0; // (the last word that the pointer was on counts)

  // `ldo.sp:67`: `{ file, line }`
  function lineOf(word) {
    const [, name, line] = /^(.+?):(\d+)(?::\d+| to \d+)?$/.exec(word) || [], now = circuit.state();
    if (!name) return undefined;
    const places = [files.fullOf(name.replace(/^~(?=\/)/, os.homedir())), ...(now ? [path.resolve(path.dirname(now.deck), name), ...now.files.filter((file) => file.endsWith(`/${name}`))] : [])], file = places.find((one) => fs.existsSync(one));
    return file && { file, line: +line };
  }
  return {
    // The words of a line that lead somewhere, and what a click does: `{ word: title }`
    async known(words, text) {
      const found = await names.known(words, text);
      return Object.fromEntries(words.flatMap((word) => (lineOf(word) ? [[word, "Show this line"]] : found[word] ? [[word, found[word].title]] : [])));
    },
    // `text`: the line that the word is in
    async open({ word, text }) {
      const to = lineOf(word) || (await names.known([word], text))[word];
      const why = !to ? `Nothing in the netlist that is open is called ${word}` : await view.keepKeys(() => (to.file ? circuit.showLine(to) : circuit.show(to.at, to.what)));
      if (why) vscode.window.setStatusBarMessage(why, 6000);
    },
    // The pointer is on a word, and the drawing lights up what that names; or on none any more
    async glance({ word, text }) {
      const mine = ++looks, { at, what } = (word && (await names.known([word], text))[word]) || {};
      if (mine === looks) circuit.glance(at, what);
    },
  };
}

module.exports = { linksOf };
