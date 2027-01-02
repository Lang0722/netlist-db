// The files on the disk: what kind of file one is, when another program has written it anew, and
// how a new text gets into it.
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");

// (package.json has them too)
const ENDINGS = ["sp", "spi", "spice", "hsp", "cir", "ckt", "cdl", "net", "netlist", "spf", "dspf"];
const COMMAND =
  /^[ \t]*\.(subckt|macro|include|inc|lib|model|param|global|options?|tran|ac|dc|end)\b/im;
// (Virtuoso writes a netlist for Spectre if nobody tells it otherwise, and calls it "netlist" too)
const SPECTRE =
  /^[ \t]*simulator[ \t]+lang[ \t]*=[ \t]*spectre\b|^\/\/ (Library|Cell|View) name:|\n[ \t]*(inline[ \t]+)?(subckt[ \t]+\S|ends([ \t]+[\w!]+)?[ \t]*$)|^[^*$\n]*\([^()\n]*\)[ \t]+(vsource|isource|resistor|capacitor|inductor)\b/m;
const VERILOG = /^[ \t]*(module[ \t]+[\w\\]|endmodule\b|`(include|timescale|define)\b)/m;
const EXPORT =
  "This program reads HSPICE, SPICE and CDL. From Virtuoso: the button “HSPICE Netlist” in the toolbar of a schematic (menu Circuit, “Connect to Virtuoso”), File → Export → CDL in its main window, or the simulator hspiceD in ADE.";
const START = 65536; // bytes: that much says what a file is
const MOST = 200; // files that are looked at again and again

const short = (folder) =>
  folder === os.homedir() || folder.startsWith(os.homedir() + path.sep)
    ? "~" + folder.slice(os.homedir().length)
    : folder;

// ----------------------------------------------------------------------- what kind of file it is

async function startOf(file) {
  const one = await fs.promises.open(file);
  const start = Buffer.alloc(START);
  const { bytesRead } = await one.read(start, 0, START, 0).finally(() => one.close());
  return start.toString("latin1", 0, bytesRead);
}
const isCalledNetlist = (file) =>
  path.basename(file) === "netlist" || ENDINGS.includes(path.extname(file).slice(1).toLowerCase());
const isListing = (file) => /\.lis$/i.test(file); // what HSPICE prints
async function isNetlist(file) {
  if (isCalledNetlist(file)) return true;
  if (isListing(file)) return false; // (the netlist is in it as well)
  const text = await startOf(file).catch(() => "");
  return COMMAND.test(text) || SPECTRE.test(text);
}
// A reader of netlists finds something in any file, and a drawing of that is wrong. So the user is
// told what the file is: [why it is not opened, what to do]. `isEmpty`: the reader has found
// nothing in it
function whyNot(text, isEmpty) {
  if (/^(\x1f\x8b|BZh|PK\x03\x04|\xfd7zXZ)/.test(text)) {
    return ["it is packed", "Unpack it, and open the file that comes out."];
  }
  if ((text.match(/[\0-\x08\x0e-\x1f]/g) || []).length > text.length / 100) {
    return ["it is not a text", EXPORT];
  }
  if (COMMAND.test(text) && !isEmpty) return undefined;
  return SPECTRE.test(text)
    ? ["it is a Spectre netlist", EXPORT]
    : VERILOG.test(text)
      ? ["it is Verilog", EXPORT]
      : undefined;
}

// Whether a text that somebody has just written, or is to write, is a netlist to draw. One that is
// not called so has to begin like one: a script or a report can have a netlist in it
const isNewNetlist = (file, text) =>
  (isCalledNetlist(file) || (/^\s*(\*|\.[a-z])/i.test(text) && COMMAND.test(text))) &&
  !whyNot(text);

// ------------------------------------------------------------------------------- when it changes

// Which state of a file this is; and those of some files, `file => stamp`, undefined for one that
// is not there
const stampOf = (file) => fs.promises.stat(file).then(({ mtimeMs, size }) => `${mtimeMs} ${size}`);
const stampsOf = async (files) =>
  new Map(
    await Promise.all(
      files.map(async (file) => [file, await stampOf(file).catch(() => undefined)]),
    ),
  );

// The files of a netlist, those first that are near it: whoever changes it is at work there, and
// the models of a process are far away
function nearFirst(deck, files) {
  const folder = path.dirname(deck);
  const away = new Map(
    [...files].map((file) => {
      const steps = path.relative(folder, file).split(path.sep);
      const up = steps.lastIndexOf("..") + 1;
      // (those below its own folder come before any other)
      return [file, file === deck ? 0 : 1000 * up + steps.length];
    }),
  );
  return [...away.keys()].sort((a, b) => away.get(a) - away.get(b));
}

// Another program can write the netlist anew, and on a network disk nobody tells of it: so its
// files are looked at now and then, the first `MOST` of them. `act` comes when they are at rest:
// all of them are as they were `rest` ms before. A large netlist is written for seconds, and a
// listing for as long as the simulator is at work
function watcher(rest, act) {
  let watched = [];
  let turn = 0;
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
  // (one that stays is watched without a gap: what is new in it while the others change is not
  // lost)
  return function watch(next) {
    const had = watched;
    watched = next.slice(0, MOST);
    if (!had.some((file) => watched.includes(file))) turn++; // these are others
    for (const file of had) if (!watched.includes(file)) fs.unwatchFile(file, changed);
    for (const file of watched) {
      if (!had.includes(file)) fs.watchFile(file, { interval: 2500, persistent: false }, changed);
    }
  };
}

// ------------------------------------------------------------------------- texts for the engine

// The engine reads files only. So these texts, `{ file: text }`, are in some for as long as
// `act([[file, own], …])` is at work
async function withTexts(texts, act) {
  const folder = await fs.promises.mkdtemp(path.join(os.tmpdir(), "circuit-"));
  const all = Object.entries(texts).map(([file, text], k) => [
    file,
    path.join(folder, String(k)),
    text,
  ]);
  try {
    for (const [, own, text] of all) await fs.promises.writeFile(own, text, { mode: 0o600 });
    return await act(all.map(([file, own]) => [file, own]));
  } finally {
    await fs.promises.rm(folder, { recursive: true, force: true });
  }
}

// ------------------------------------------------------------------------- a new text for a file

const { access, chmod, chown, mkdir, open, readFile, realpath, rename, rm, stat, writeFile } =
  fs.promises;
// May the person not write it? (A new file could still take its place, but where a design is under
// version control this is how a file says that it is not checked out)
async function isLocked(file) {
  const { mode } = await stat(file).catch(() => ({}));
  return (
    mode !== undefined &&
    (!(mode & 0o222) ||
      (await access(file, fs.constants.W_OK).then(
        () => false,
        () => true,
      )))
  );
}
// Puts `data` into a file in one step: so nobody reads half of it. One that has other names, or is
// in a folder that takes no new file, is written in place. If there is no room for it, the file
// stays as it was
async function replace(file, data) {
  const target = await realpath(file).catch(() => file);
  const old = await stat(target).catch(() => undefined);
  const next = path.join(path.dirname(target), `.circuit-${crypto.randomBytes(6).toString("hex")}`);
  if (!old) await mkdir(path.dirname(target), { recursive: true });
  if (!old || old.nlink === 1) {
    try {
      const own = await open(next, "wx");
      await own
        .writeFile(data)
        .then(() => own.datasync())
        .finally(() => own.close()); // (only then it is sure that there was room)
      if (old) {
        const { uid, gid } = await stat(next);
        await chmod(next, old.mode & 0o777);
        if (uid !== old.uid || gid !== old.gid) await chown(next, old.uid, old.gid);
      }
      return await rename(next, target);
    } catch (e) {
      if (!old || /^(ENOSPC|EDQUOT)$/.test(e.code)) throw e;
    } finally {
      await rm(next, { force: true });
    }
  }
  const had = await readFile(target);
  await writeFile(target, data).catch(async (e) => {
    await writeFile(target, had);
    throw e;
  });
}

// All of these files get their new text, `{ file: data }`, or none of them
async function replaceAll(texts) {
  const all = Object.entries(texts);
  const did = [];
  const left = [];
  try {
    for (const [file, data] of all) {
      const had =
        all.length > 1
          ? await readFile(file).catch((e) => {
              if (e.code !== "ENOENT") throw e;
            })
          : undefined; // (one alone stays as it was if it cannot be written)
      await replace(file, data);
      did.push([file, had]);
    }
  } catch (e) {
    for (const [file, had] of did) {
      await (had ? replace(file, had) : rm(file, { force: true })).catch(() =>
        left.push(path.basename(file)),
      );
    }
    throw left.length
      ? new Error(
          `${e.message}. And what ${left.join(", ")} had before could not be written again: it is in the history`,
        )
      : e;
  }
}

module.exports = {
  ENDINGS,
  START,
  short,
  startOf,
  isCalledNetlist,
  isListing,
  isNetlist,
  isNewNetlist,
  whyNot,
  stampOf,
  stampsOf,
  nearFirst,
  watcher,
  withTexts,
  isLocked,
  replace,
  replaceAll,
};
