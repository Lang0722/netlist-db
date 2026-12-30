// The desk of a designer, for the tests: a stand-in for Virtuoso (cadence.js), the netlist that it has written, and the part of the
// workbench that knows both (../sync.js), with the real engine and without VS Code.
const fs = require("fs");
const os = require("os");
const path = require("path");
const { Engine } = require("../client");
const { Base } = require("../base");
const { stampOf } = require("../files");
const { Origins } = require("../origin");
const { Bridge, Fault } = require("../bridge");
const { Sync } = require("../sync");
const { Virtuoso } = require("../virtuoso");
const { Cadence } = require("./cadence");
const { samples, calls } = require("./library");
const { netlist, read, differences } = require("./netlister");

const tool = process.env.CIRCUIT_ENGINE, STAMP = "Mar  3 10:12:45 2025";

// The bridge is left out: the lines go to the stand-in. `fault`: what the next one ends with: its kind, or [kind, why]. With "off" and
// "far" nobody is there then, and no other way leads there. `more`: other stand-ins, which the designer has open as well
class Direct extends Virtuoso {
  constructor(v) {
    super(path.join(__dirname, "../virtuoso.il"));
    Object.assign(this, { v, more: [], lines: [], fault: undefined, gone: undefined, far: undefined }); // (`far`: the machine, if it is another one)
  }
  async near() {
    const runIn = (v) => async (line) => {
      const [fault, why] = [this.fault].flat();
      this.fault = undefined;
      if (fault === "off" || fault === "far") throw (this.gone = new Fault(fault, "", { why }));
      this.lines.push(line);
      const text = v.ask(line);
      if (fault) throw new Fault(fault, "no answer", { isLost: true }); // (Virtuoso has done it, and nobody has heard of it)
      return text;
    };
    this.gone = undefined;
    return [[this.v, ...this.more].map((v, k) => Object.assign(new Bridge({ at: {}, key: "", place: `here:${k + 1}`, port: k + 1, far: this.far }), { daemon: {}, heard: Infinity, run: runIn(v) })), new Fault("off", "")];
  }
  async again(home) {
    if (this.gone) throw this.gone;
    return super.again(home);
  }
}

// `isKit`: the transistors are X lines in the file, as those of many kits are: `xm7 … nch` for M7. A test has them as M lines all the same
async function desk(t, { libraries = samples(), lib = "comp_lib", cell = "tb_comp", options, text, isKit } = {}) {
  const inFile = (what) => (isKit ? what.replace(/^mm(?=\d)/gm, "xm") : what), inTest = (what) => (isKit ? what.replace(/\bxm(?=\d)/g, "mm") : what);
  const v = calls(new Cadence(libraries, options)), folder = fs.mkdtempSync(path.join(os.tmpdir(), "desk-")), file = path.join(folder, "netlist"), virtuoso = new Direct(v), views = [], write = (what) => fs.writeFileSync(file, inFile(what));
  const base = new Base(path.join(folder, "kept"), 0), sync = new Sync({ virtuoso, base, origins: new Origins(base), faultOf: ({ kind, message }) => [kind, message], tell: (view) => views.push(view) });
  let engine;
  const own = {
    v, file, folder, virtuoso, sync, views, write, was: text || netlist(v, lib, cell),
    // The netlist is read, as the plugin does it when the file is new
    async read() {
      if (engine) engine.dispose();
      const stamp = await stampOf(file), one = (engine = new Engine(tool, file, () => {}));
      await one.ask("cells");
      const since = async (texts) => { const all = Object.entries(texts).map(([name, what], k) => { const at = path.join(folder, `old${k}`); fs.writeFileSync(at, what, "latin1"); return [name, at]; }); return one.ask("since", ...all.flat()); };
      await sync.read({ deck: file, files: await one.ask("files"), stamp, ask: (...question) => one.ask(...question), since, isOpen: () => one === engine });
      return own;
    },
    // [[a text of it, what takes its place]]
    async change(...all) {
      write(all.reduce((one, [from, to]) => { if (!one.includes(from)) throw new Error(`not in the netlist: ${from}`); return one.replace(from, to); }, inTest(fs.readFileSync(file, "utf8"))));
      return own.read();
    },
    view: () => sync.view(),
    // What the designer sees: "strongarm mm7 value w: 4e-6 -> 8e-6 do"
    list: () => (sync.view() ? sync.view().sheets : []).flatMap(({ name, rows, why, no }) => [...(why ? [`${name}: ${why[0]}`] : []), ...(no ? [`${name}: ${no[0]}`] : []), ...rows.flatMap(({ element, is, items, isDone }) => (items.length ? items : [{ what: is }]).map(({ what, name: value, was = "", now = "", state = "?", why: reason, here, note }) => [name, element, what, value && `${value}:`, was || now ? `${was} -> ${now}` : "", isDone ? "done" : state, reason && `(${reason})`, here && `[${here}]`, note && `{${note}}`].filter(Boolean).join(" ")))]).map(inTest),
    schematic: (name) => v.file(lib, name, "schematic").what,
    // Virtuoso netlists again. What is different from the netlist here: nothing, if all of it has come over
    again: () => differences(read(netlist(v, lib, cell)), read(inTest(fs.readFileSync(file, "utf8")))),
    netlist: () => netlist(v, lib, cell, { date: "Mar  4 09:00:00 2025" }),
  };
  t.after(() => { if (engine) engine.dispose(); fs.rmSync(folder, { recursive: true }); });
  write(own.was);
  fs.utimesSync(file, new Date(STAMP), new Date(STAMP));
  await own.read();
  return own;
}

module.exports = { desk, tool, Direct };
