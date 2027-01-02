// The names of devices and nets: how the netlist writes them, how the schematic does, and what
// stands behind one of them.

const low = (name) => String(name ?? "").toLowerCase();
// A name as hspiceD writes it, as CwbPlain of virtuoso.il does: I1<0> becomes i1_0. And without any
// special character
const plain = (name) => low(name).replace(/</g, "_").replace(/>/g, "");
const loose = (name) =>
  low(name)
    .split(/[^a-z0-9]+/)
    .filter(Boolean)
    .join("_");

// The names behind one: I1<1:0> is I1<1> and I1<0>, a,b<0:1> is a, b<0> and b<1>, and <*2>a is a
// twice
function spread(name) {
  if (!/[<,(]/.test(name)) return [name];
  return listed(String(name)).flatMap((one) => {
    const [, many, what] = /^<\*(\d+)>(.+)$/.exec(one) || [];
    const [, group] = /^\((.*)\)$/.exec(one) || [];
    const [, base, places] = /^([^<]*)<(.+)>$/.exec(one) || [];
    return many
      ? times(Number(many), spread(what))
      : group
        ? spread(group)
        : places
          ? numbered(places).map((n) => `${base}<${n}>`)
          : [one];
  });
}
// What is between the commas that are not in brackets
function listed(text) {
  const all = [""];
  let depth = 0;
  for (const c of text) {
    if (/[<(]/.test(c)) depth++;
    else if (/[>)]/.test(c)) depth--;
    if (c === "," && !depth) all.push("");
    else all[all.length - 1] += c;
  }
  return all;
}
const times = (n, all) => Array.from({ length: n }, () => all).flat();
// 3:0, 0:6:2 (each second one), 0:1*2 (each one twice), (0:1)*2 (all of them twice)
const numbered = (text) =>
  listed(text).flatMap((one) => {
    const [, group, all] = /^\((.*)\)\*(\d+)$/.exec(one) || [];
    const [, a, b = a, by = 1, each = 1] =
      /^(\d+)(?::(\d+)(?::(\d+))?)?(?:\*(\d+))?$/.exec(one) || [];
    if (group) return times(Number(all), numbered(group));
    return a === undefined
      ? [one]
      : Array.from({ length: Math.floor(Math.abs(a - b) / by) + 1 }, (_, k) =>
          times(Number(each), [Number(a) + k * by * Math.sign(b - a)]),
        ).flat();
  });
// The net of a pin that several devices have together: <*2>a is a
const bare = (net) => {
  const all = net ? new Set(spread(net)) : new Set();
  return all.size === 1 ? [...all][0] : net;
};

// (a name that Virtuoso gives to a net without one)
const isMade = (name) => /^net\d+$/i.test(name);
// (the pin of a symbol for ground or a supply names its net)
const isGlobal = (name) => /!$/.test(name);
const isName = (name) => /^[A-Za-z_]\w*$/.test(name);
const isNet = (name) => /^[A-Za-z_]\w*(<\d+>)?!?$/.test(name); // (names that can be given)

// Finds things by a name of the netlist: [[their name, thing]]
class Names {
  constructor(all) {
    this.all = [plain, loose].map((how) => {
      const found = new Map();
      for (const [name, one] of all) found.set(how(name), [...(found.get(how(name)) || []), one]);
      return [how, found];
    });
  }
  of(name) {
    for (const [how, found] of this.all) if (found.has(how(name))) return found.get(how(name));
    return [];
  }
}
// The netlister puts the letter that HSPICE needs in front of some names: M7 is mm7 or m7, I0 is
// xi0
const cut = (word) => (word.length > 1 ? word.slice(1) : word);
// The name of a new device in the schematic, made like those of the others: [[a word of the
// netlist, its name there]]
function nameFor(word, others) {
  const [like] = others.filter(([other]) => low(other[0]) === low(word[0]));
  const isCut = like ? plain(like[1]) !== plain(like[0]) : /^[a-z]{2}/i.test(word);
  const name = isCut ? cut(word) : word;
  return !like || like[1] !== low(like[1]) ? name.toUpperCase() : name;
}

// ----------------------------------------------------------------------- what is what in a level
// of the netlist

// Finds one of `all()` by a name. Each of the `ways` is `[what the name looks like in it, what the
// name of such a thing looks like]`, and the first one that leads to something counts
function finderOf(all, nameOf, ways) {
  const tables = new Map();
  return (name) => {
    for (const way of ways) {
      const [how, own] = way;
      if (!tables.has(way)) {
        tables.set(way, new Map([...all()].reverse().map((one) => [own(nameOf(one)), one])));
      } // (of two with one name it is the first)
      const found = tables.get(way).get(how(name));
      if (found !== undefined) return found;
    }
  };
}
// What a netlister has made of the names in a schematic, in its level `{ elements, ports }`
function namesIn({ elements, ports = [] }) {
  const nets = () =>
    new Set([...ports, ...elements.flatMap((e) => e.pins || [])].map(([, net]) => net));
  const ground = (name) => (/^(gnd|ground)!?$/i.test(name) ? "0" : undefined);
  const behind = (how) => (name) => cut(how(name));
  return {
    // The element for a device: M0 became m0 or mm0, or xm0 when it is a cell of the PDK
    elementOf: finderOf(
      () => elements,
      (e) => e.name,
      [
        [low, low],
        [low, behind(low)],
        [loose, loose],
        [loose, behind(loose)],
      ],
    ),
    // A net, as it is written there; undefined: it is not in the level
    netOf: finderOf(nets, (net) => net, [
      [low, low],
      [loose, loose],
      [ground, low],
    ]),
  };
}

// ----------------------------------------------------------------------- a name that goes from one
// device to another

// M9 is gone, and what was M8 is M9 now. The rows of the engine that hang together in this way are
// a chain: each device gets the name that the next one had. (`isRing`: so does the last one, as
// when two have exchanged their names)
function chainsOf(rows) {
  const before = new Map(
    rows.filter(({ is }) => is !== "new").map((row) => [low(row.was || row.element), row]),
  );
  const after = new Map(
    rows.filter(({ is }) => is !== "gone").map((row) => [low(row.element), row]),
  );
  const other = (row, one) => (one === row ? undefined : one);
  const next = (row) => (row.is === "gone" ? undefined : other(row, before.get(low(row.element))));
  const last = (row) =>
    row.is === "new" ? undefined : other(row, after.get(low(row.was || row.element)));
  const left = new Set(rows.filter((row) => next(row) || last(row)));
  const chains = [];
  for (const isRing of [false, true]) {
    for (const row of left) {
      if (!isRing && last(row)) continue; // (the beginning of its chain comes yet, or it has none)
      const chain = [];
      for (let one = row; one && left.delete(one); one = next(one)) chain.push(one);
      chains.push({ rows: chain, isRing });
    }
  }
  return chains;
}
// How far a schematic is with these: Map(row: has its device the new name there, or is it gone).
// `has(name)`: a device has this name. One name of a chain is free there: the devices before it are
// still as they were, and those behind it are done. None is free as long as the device at the end
// has to go, or when the new one at the beginning has come. null: the names do not tell it
function howFar(chains, has) {
  return new Map(
    chains.flatMap(({ rows, isRing }) => {
      const isNew = rows[0].is === "new";
      const isGone = rows[rows.length - 1].is === "gone";
      const names = [
        ...(isNew ? [] : [rows[0].was || rows[0].element]),
        ...rows.filter(({ is }) => is !== "gone").map(({ element }) => element),
      ];
      const free = names.flatMap((name, k) => (has(name) ? [] : [k]));
      const place =
        isRing || free.length > 1
          ? undefined
          : free.length
            ? free[0]
            : isNew === isGone
              ? undefined
              : isNew
                ? -1
                : names.length;
      return rows.map((row, k) => [row, place === undefined ? null : place <= (isNew ? k - 1 : k)]);
    }),
  );
}

// ----------------------------------------------------------------------- a net that has another
// name

// The nets of a cell of the engine whose names are not the same in the netlist now and when
// Virtuoso wrote it. The schematic has the names from before: { before: Map(name now: name then),
// after: Map(name then: name now, "" when it is gone), fresh: a Set of the names of new nets }. A
// new net can have the name that another one had: `before` has a free one for it. `level`: the cell
// as it is now
function netsOf({ nets = [], ports: { renamed = [] } = {} }, { elements }) {
  const all = [...nets, ...renamed];
  const after = new Map(all.filter(([, was]) => was).map(([, was, now]) => [low(was), now]));
  const before = new Map(
    all.filter(([, was, now]) => was && now).map(([, was, now]) => [low(now), was]),
  );
  const fresh = all.filter(([, was]) => !was).map(([, , now]) => now);
  const taken = fresh.filter((net) => after.has(low(net)));
  const names = new Set(
    taken.length ? elements.flatMap(({ pins }) => pins.map(([, net]) => low(net))) : [],
  );
  for (const net of taken) {
    before.set(
      low(net),
      freeName(net, (name) => after.has(name) || names.has(name)),
    );
  }
  return { before, after, fresh: new Set(fresh.map(low)) };
}
// A name like that of this net, which no other one has: q<1> is q_2<1>. `isTaken` gets it in lower
// case
function freeName(net, isTaken) {
  const [, base, bit = ""] = /^(.*?)(<\d+>)?$/.exec(net);
  const name = (k) => `${base}_${k}${bit}`;
  let k = 2;
  while (isTaken(low(name(k)))) k++;
  return name(k);
}

module.exports = {
  low,
  plain,
  loose,
  spread,
  bare,
  isMade,
  isGlobal,
  isName,
  isNet,
  Names,
  cut,
  nameFor,
  namesIn,
  chainsOf,
  howFar,
  netsOf,
  freeName,
};
