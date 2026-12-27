// Where a word on the page leads: to a line of a file, or to a place in the drawing (names.js, cite.js).
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");

function linksOf({ circuit, cites, files, names, view }) {
  // `ldo.sp:67`: `{ file, line }`
  function lineOf(word) {
    const [, name, line] = /^(.+?):(\d+)(?::\d+| to \d+)?$/.exec(word) || [], now = circuit.state();
    if (!name) return undefined;
    const places = [files.fullOf(name.replace(/^~(?=\/)/, os.homedir())), ...(now ? [path.resolve(path.dirname(now.deck), name), ...now.files.filter((file) => file.endsWith(`/${name}`))] : [])], file = places.find((one) => fs.existsSync(one));
    return file && { file, line: +line };
  }
  // The words of a line that lead somewhere, and what a click does: `{ word: title }`
  async function known(words, text, isName) {
    const found = await names.known(words, text, isName);
    return Object.fromEntries(words.flatMap((word) => (lineOf(word) ? [[word, "Show this line"]] : found[word] ? [[word, found[word].title]] : [])));
  }
  // Where something on the page leads: `{ file, line }` or `{ at, what }`. It is a `word` in a line of the agent (that it has
  // written as a name, `isName`), the `full` name of what a message cites, or the place itself
  async function placeOf({ word, text, isName, full, at, what }) {
    return at !== undefined ? { at, what } : lineOf(full || word) || (full ? cites.placeOf(full) : (await names.known([word], text, isName))[word]);
  }
  async function open(m) {
    const to = await placeOf(m), why = !to ? `Nothing in the netlist that is open is called ${m.full || m.word}` : await view.keepKeys(() => (to.file ? circuit.showLine(to) : circuit.show(to.at, to.what)));
    if (why) vscode.window.setStatusBarMessage(why, 6000);
  }
  return { known, placeOf, open };
}

module.exports = { linksOf };
