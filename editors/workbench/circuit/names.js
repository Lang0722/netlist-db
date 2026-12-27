// The names of devices and nets: how the netlist writes them, how the schematic does, and what stands behind one of them.

const low = (name) => String(name ?? "").toLowerCase();
// A name as hspiceD writes it, as CwbPlain of virtuoso.il does: I1<0> becomes i1_0. And without any special character
const plain = (name) => low(name).replace(/</g, "_").replace(/>/g, ""), loose = (name) => low(name).split(/[^a-z0-9]+/).filter(Boolean).join("_");

// The names behind one: I1<1:0> is I1<1> and I1<0>, a,b<0:1> is a, b<0> and b<1>, and <*2>a is a twice
function spread(name) {
  if (!/[<,(]/.test(name)) return [name];
  return listed(String(name)).flatMap((one) => {
    const [, many, what] = /^<\*(\d+)>(.+)$/.exec(one) || [], [, group] = /^\((.*)\)$/.exec(one) || [], [, base, places] = /^([^<]*)<(.+)>$/.exec(one) || [];
    return many ? times(Number(many), spread(what)) : group ? spread(group) : places ? numbered(places).map((n) => `${base}<${n}>`) : [one];
  });
}
// What is between the commas that are not in brackets
function listed(text) {
  const all = [""];
  let depth = 0;
  for (const c of text) {
    if (/[<(]/.test(c)) depth++; else if (/[>)]/.test(c)) depth--;
    if (c === "," && !depth) all.push(""); else all[all.length - 1] += c;
  }
  return all;
}
const times = (n, all) => Array.from({ length: n }, () => all).flat();
// 3:0, 0:6:2 (each second one), 0:1*2 (each one twice), (0:1)*2 (all of them twice)
const numbered = (text) => listed(text).flatMap((one) => {
  const [, group, all] = /^\((.*)\)\*(\d+)$/.exec(one) || [], [, a, b = a, by = 1, each = 1] = /^(\d+)(?::(\d+)(?::(\d+))?)?(?:\*(\d+))?$/.exec(one) || [];
  if (group) return times(Number(all), numbered(group));
  return a === undefined ? [one] : Array.from({ length: Math.floor(Math.abs(a - b) / by) + 1 }, (_, k) => times(Number(each), [Number(a) + k * by * Math.sign(b - a)])).flat();
});
// The net of a pin that several devices have together: <*2>a is a
const bare = (net) => { const all = net ? new Set(spread(net)) : new Set(); return all.size === 1 ? [...all][0] : net; };

const isMade = (name) => /^net\d+$/i.test(name); // (a name that Virtuoso gives to a net without one)
const isGlobal = (name) => /!$/.test(name); // (the pin of a symbol for ground or a supply names its net)
const isName = (name) => /^[A-Za-z_]\w*$/.test(name), isNet = (name) => /^[A-Za-z_]\w*(<\d+>)?!?$/.test(name); // (names that can be given)

// Finds things by a name of the netlist: [[their name, thing]]
class Names {
  constructor(all) { this.all = [plain, loose].map((how) => { const found = new Map(); for (const [name, one] of all) found.set(how(name), [...(found.get(how(name)) || []), one]); return [how, found]; }); }
  of(name) { for (const [how, found] of this.all) if (found.has(how(name))) return found.get(how(name)); return []; }
}
// The netlister puts the letter that HSPICE needs in front of some names: M7 is mm7 or m7, I0 is xi0
const cut = (word) => (word.length > 1 ? word.slice(1) : word);
// The name of a new device in the schematic, made like those of the others: [[a word of the netlist, its name there]]
function nameFor(word, others) {
  const [like] = others.filter(([other]) => low(other[0]) === low(word[0])), isCut = like ? plain(like[1]) !== plain(like[0]) : /^[a-z]{2}/i.test(word), name = isCut ? cut(word) : word;
  return !like || like[1] !== low(like[1]) ? name.toUpperCase() : name;
}

module.exports = { low, plain, loose, spread, bare, isMade, isGlobal, isName, isNet, Names, cut, nameFor };
