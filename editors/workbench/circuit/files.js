// The files on the disk: what kind of file one is, and when another program has written it anew.
const fs = require("fs");
const os = require("os");
const path = require("path");

const ENDINGS = ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"]; // (package.json has them too)
const COMMAND = /^[ \t]*\.(subckt|macro|include|inc|lib|model|param|global|options?|tran|ac|dc|end)\b/im;
// (Virtuoso writes a netlist for Spectre if nobody tells it otherwise, and calls it "netlist" too)
const SPECTRE = /^[ \t]*simulator[ \t]+lang[ \t]*=[ \t]*spectre\b|^\/\/ (Library|Cell|View) name:|\n[ \t]*(inline[ \t]+)?(subckt[ \t]+\S|ends([ \t]+[\w!]+)?[ \t]*$)|^[^*$\n]*\([^()\n]*\)[ \t]+(vsource|isource|resistor|capacitor|inductor)\b/m;
const VERILOG = /^[ \t]*(module[ \t]+[\w\\]|endmodule\b|`(include|timescale|define)\b)/m;
const EXPORT = "This program reads HSPICE, SPICE and CDL. From Virtuoso: the button “HSPICE Netlist” in the toolbar of a schematic (menu Circuit, “Connect to Virtuoso”), File → Export → CDL in its main window, or the simulator hspiceD in ADE.";
const START = 65536; // bytes: that much says what a file is

const short = (folder) => (folder === os.homedir() || folder.startsWith(os.homedir() + path.sep) ? "~" + folder.slice(os.homedir().length) : folder);

// ----------------------------------------------------------------------- what kind of file it is

async function startOf(file) {
  const one = await fs.promises.open(file), start = Buffer.alloc(START);
  const { bytesRead } = await one.read(start, 0, START, 0).finally(() => one.close());
  return start.toString("latin1", 0, bytesRead);
}
const isCalledNetlist = (file) => path.basename(file) === "netlist" || ENDINGS.includes(path.extname(file).slice(1).toLowerCase());
const isListing = (file) => /\.lis$/i.test(file); // what HSPICE prints
async function isNetlist(file) {
  if (isCalledNetlist(file)) return true;
  if (isListing(file)) return false; // (the netlist is in it as well)
  const text = await startOf(file).catch(() => "");
  return COMMAND.test(text) || SPECTRE.test(text);
}
// A reader of netlists finds something in any file, and a drawing of that is wrong. So the user is told what the file is:
// [why it is not opened, what to do]. `isEmpty`: the reader has found nothing in it
function whyNot(text, isEmpty) {
  if (/^(\x1f\x8b|BZh|PK\x03\x04|\xfd7zXZ)/.test(text)) return ["it is packed", "Unpack it, and open the file that comes out."];
  if ((text.match(/[\0-\x08\x0e-\x1f]/g) || []).length > text.length / 100) return ["it is not a text", EXPORT];
  if (COMMAND.test(text) && !isEmpty) return undefined;
  return SPECTRE.test(text) ? ["it is a Spectre netlist", EXPORT] : VERILOG.test(text) ? ["it is Verilog", EXPORT] : undefined;
}

// ------------------------------------------------------------------------------- when it changes

// Which state of a file this is; and those of some files, `file => stamp`, undefined for one that is not there
const stampOf = (file) => fs.promises.stat(file).then(({ mtimeMs, size }) => `${mtimeMs} ${size}`);
const stampsOf = async (files) => new Map(await Promise.all(files.map(async (file) => [file, await stampOf(file).catch(() => undefined)])));

// Another program can write the netlist anew, and on a network disk nobody tells of it: so its files are looked at now and then.
// `act` comes when they are at rest: all of them are as they were `rest` ms before. A large netlist is written for seconds, and a
// listing for as long as the simulator is at work
function watcher(rest, act) {
  let watched = [], turn = 0;
  const stamps = async () => String([...(await stampsOf(watched)).values()]);
  async function changed(now) {
    const own = ++turn;
    if (!now.mtimeMs) return; // (it is gone: another one comes in its place)
    for (let was, is = await stamps(); own === turn; is = await stamps()) {
      if (is === was) return act();
      was = is;
      await new Promise((done) => setTimeout(done, rest));
    }
  }
  // (one that stays is watched without a gap: what is new in it while the others change is not lost)
  return function watch(next) {
    const had = watched;
    watched = next.slice(0, 200);
    if (!had.some((file) => watched.includes(file))) turn++; // these are others
    for (const file of had) if (!watched.includes(file)) fs.unwatchFile(file, changed);
    for (const file of watched) if (!had.includes(file)) fs.watchFile(file, { interval: 2500, persistent: false }, changed);
  };
}

// ------------------------------------------------------------------------- texts for the engine

// The engine reads files only. So these texts, `{ file: text }`, are in some for as long as `act([[file, own], …])` is at work
async function withTexts(texts, act) {
  const folder = await fs.promises.mkdtemp(path.join(os.tmpdir(), "circuit-")), all = Object.entries(texts).map(([file, text], k) => [file, path.join(folder, String(k)), text]);
  try {
    for (const [, own, text] of all) await fs.promises.writeFile(own, text, { mode: 0o600 });
    return await act(all.map(([file, own]) => [file, own]));
  } finally {
    await fs.promises.rm(folder, { recursive: true, force: true });
  }
}

module.exports = { ENDINGS, COMMAND, START, short, startOf, isCalledNetlist, isListing, isNetlist, whyNot, stampOf, stampsOf, watcher, withTexts };
