// What a name means in the circuit that is open. A model and a person name a thing in many ways:
// XLDO.XAMP.MN0, or MN0 while its level is open; /I0/M7 as Virtuoso shows it; v(xldo.gate);
// error_amp, a cell. The library knows them all (src/view/name_reader.h).
//
// A place is `{ at, what, level, cell }`: the path of a level, and `{ part }` or `{ net }` in it;
// without that it is the level itself. `level`: the one that the name leads to, of a block that in
// it. `cell`: the cell that was called by its name.
const join = (above, name) => (above ? `${above}.${name}` : name);
const levelName = (at) => at || "the top level";

function placesOf(circuit) {
  // `how`, `levels`: see the question `place` in engine/main.cc
  async function ask(name, how, levels) {
    const { error, at, part, net, ...more } = await circuit.ask(
      "place",
      String(name).replace(/\s+/g, " ").trim(),
      how,
      ...levels,
    );
    if (error) throw new Error(error);
    return at === undefined
      ? undefined
      : {
          at,
          what: part !== undefined ? { part } : net !== undefined ? { net } : undefined,
          ...more,
        };
  }
  const here = () => circuit.state().level.path;
  // The place that a name means in the level `near`, or else anywhere. It throws that there is
  // none, with the names that are like it
  const find = (name, near = here()) => ask(name, "", [near]);
  // The same in the first of these levels that has it, or undefined. `isWord`: it can be any word
  // of a text, and counts only if an element there or a cell is called so
  const known = (name, levels = [here()], isWord = false) =>
    ask(name, isWord ? "word" : "name", levels).catch(() => undefined);

  // (`what` can be several things, `{ parts, nets }`)
  function wordsFor({ at, what, cell }) {
    if (!what) return `the schematic of ${levelName(at)}${cell ? ` (cell ${cell})` : ""}`;
    const {
      part,
      net,
      parts = part === undefined ? [] : [part],
      nets = net === undefined ? [] : [net],
    } = what;
    return `${circuit.library().Words.names([...parts, ...nets.map((name) => `the net ${name}`)], 12)} in the schematic of ${levelName(at)}`;
  }
  return { find, known, wordsFor };
}

module.exports = { placesOf, join, levelName };
