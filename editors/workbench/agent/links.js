// Where a word of the terminal leads: to a file or a line of it, to a picture, or to a place in the drawing (names.js).
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { isPicture, isText } = require("./files");

function linksOf({ circuit, files, names, view }) {
  let looks = 0; // (the last word that the pointer was on counts)

  // The file that a word names: `ldo.sp:67`, `verify/tb_ldo.sp`, `ldo_tr0_traces.png`
  function fileOf(word) {
    const [, name, line] = /^(.+?):(\d+)(?::\d+| to \d+)?$/.exec(word) || (/\.\w+$/.test(word) ? [word, word] : []), now = circuit.state();
    if (!name) return undefined;
    const places = [files.fullOf(name.replace(/^~(?=\/)/, os.homedir())), ...(now ? [path.resolve(path.dirname(now.deck), name), ...now.files.filter((file) => file.endsWith(`/${name}`))] : [])], file = places.find((one) => fs.existsSync(one));
    if (!file) return undefined;
    if (line) return { title: "Show this line", open: () => circuit.showLine({ file, line: +line }) };
    if (isPicture(file)) return { title: "Show this picture", open: () => files.showPicture(file) };
    return isText(file) ? { title: "Show this file", open: async () => void (await circuit.showText({ file, lines: [] })) } : undefined; // (the drawing stays where it is)
  }
  // Where words of a line lead, `{ word: { title, open } }`. `open` answers why it does not
  async function leadsOf(words, text) {
    const found = await names.known(words, text), placeOf = (one) => one && { title: one.title, open: () => circuit.show(one.at, one.what) };
    return Object.fromEntries(words.map((word) => [word, fileOf(word) || placeOf(found[word])]).filter(([, to]) => to));
  }
  return {
    // The words of a line that lead somewhere, and what a click does: `{ word: title }`
    known: async (words, text) => Object.fromEntries(Object.entries(await leadsOf(words, text)).map(([word, { title }]) => [word, title])),
    // `text`: the line that the word is in
    async open({ word, text }) {
      const to = (await leadsOf([word], text))[word], why = to ? await view.keepKeys(to.open) : `Nothing in the netlist that is open is called ${word}`;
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
