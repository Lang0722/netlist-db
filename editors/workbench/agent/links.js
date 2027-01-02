// Where a word of the terminal leads: to a file or a line of it, to a picture, or to a place in the
// drawing (names.js).
const { inform } = require("./boxes");
const os = require("os");
const path = require("path");
const { kindOf } = require("./files");

const LINE = /^(.+?):(\d+)(?:[:-]\d+)?$/; // `ldo.sp:67`, `ldo.sp:67:3`, `ldo.sp:67-70`
// `verify/tb_ldo.sp`, `ldo_tr0_traces.png`. (`1.2003V` has no such ending)
const FILE = /\.[a-z]\w*$/i;

function linksOf({ circuit, files, names, view }) {
  let looks = 0; // (the last word that the pointer was on counts)

  // The file that a word names
  async function fileOf(word) {
    const [, name, line] = LINE.exec(word) || (FILE.test(word) ? [word, word] : []);
    const now = circuit.state();
    if (!name) return undefined;
    for (const file of [
      files.fullOf(name.replace(/^~(?=\/)/, os.homedir())),
      ...(now
        ? [
            path.resolve(path.dirname(now.deck), name),
            ...now.files.filter((one) => one.endsWith(`/${name}`)),
          ]
        : []),
    ]) {
      const kind = await kindOf(file);
      if (kind === "text" && line) {
        return { title: "Show this line", open: () => circuit.showLine({ file, line: +line }) };
      }
      if (kind === "picture" && !line) {
        return { title: "Show this picture", open: () => files.showPicture(file) };
      }
      if (kind === "text") {
        return {
          title: "Show this file",
          open: async () => void (await circuit.showText({ file, lines: [] })),
        };
      } // (the drawing stays where it is)
    }
    return undefined;
  }
  // Where words of the line `text` lead, `{ title, open }` for each, or nothing. `open` answers why
  // it does not. A word can be a part of the one with the number `whole` (media/names.js). Then it
  // is no file, `tb.sp` is another one than `verify/tb.sp`, unless it `isPlace`
  async function leadsOf(words, text) {
    const own = await Promise.all(
      words.map(({ word, whole, isPlace }) =>
        whole === undefined || isPlace ? fileOf(word) : undefined,
      ),
    );
    const others = new Set(
      words.filter(({ whole }, k) => !own[k] && !own[whole]).map(({ word }) => word),
    ); // (to look for a name in a very large netlist takes a while)
    const found = await names.known([...others], text);
    const placeOf = (one) =>
      one && { title: one.title, open: () => circuit.show(one.at, one.what) };
    return words.map(({ word }, k) => own[k] || placeOf(found[word]));
  }
  return {
    // What a click on each of these words does; nothing: it leads nowhere
    titles: async (words, text) => (await leadsOf(words, text)).map((to) => to && to.title),
    async open({ word, whole, isPlace, text }) {
      const [to] = await leadsOf([{ word, whole, isPlace }], text);
      const why = to
        ? await view.keepKeys(to.open)
        : `Nothing in the netlist that is open is called ${word}`;
      if (why) inform(why);
    },
    // The pointer is on a word, and the drawing lights up what that names; or on none any more
    async glance({ word, text }) {
      const mine = ++looks;
      const { at, what } = (word && (await names.known([word], text))[word]) || {};
      if (mine === looks) circuit.glance(at, what);
    },
  };
}

module.exports = { linksOf };
