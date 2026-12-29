// Which elements of the open level are drawn. A designer often wants to know a part of a large schematic, and how that works: then
// only its elements are drawn, and a net that leads to others has an open pin, where the drawing can go on.
//
// `only` is `{ names, isOwn }`, the elements of the part, or undefined: all are drawn. A level that is too large for one drawing
// always has only a part: what was picked last, or what the designer has put together (`isOwn`), which stays, and grows by what is
// picked. `around(parts, nets, most)` asks the engine about them, in the open level (its question of this name).
const Only = (() => {
  const MANY = 40, FEW = 12, AT_ONCE = 300; // elements on a net that are drawn for it; that come with their neighbours; and all of those
  const unique = (all) => [...new Set(all)], isLarge = (level) => level.count > level.elements.length || level.elements.length > Schematic.MOST;

  // All that is on these nets; undefined: it is too much
  async function onNets(nets, around) {
    const { nets: all = [] } = await around([], nets, MANY + 1);
    return all.length && all.reduce((sum, { others }) => sum + others, 0) <= MANY ? unique(all.flatMap(({ names }) => names)) : undefined;
  }
  function hasNets(level, only, nets) {
    const names = new Set(only.names), there = new Set(level.elements.filter((e) => names.has(e.name)).flatMap((e) => e.pins.map(([, net]) => net)));
    return nets.every((net) => there.has(net));
  }

  // What has to be drawn so that `parts` and `nets` of the level can be seen: `only` as it is, or more of the level, or all of it.
  // (The level has the elements of `only`, also a very large one)
  async function roomFor(level, only, parts, nets, around) {
    const isAll = !isLarge(level);
    if (!(parts.length || nets.length) || (!only && isAll)) return only;
    if (only && only.names.length > Schematic.MOST) only = undefined; // (it is too large for a drawing: with more of it nothing would ever be drawn)
    const own = new Set(only && only.names), more = parts.filter((name) => !own.has(name));
    if (only && !more.length && hasNets(level, only, nets)) return only;
    if (parts.length > 1 && isAll) return undefined; // (several were selected somewhere else: where are they in all of it?)
    if (nets.length) more.push(...((await onNets(nets, around)) || []));
    if (!more.length) return isAll ? undefined : only;
    return only && only.isOwn ? { names: unique([...only.names, ...more]), isOwn: true } : { names: unique([...parts, ...more]), isOwn: parts.length > 1 };
  }

  // `parts` alone, or without them all that is on these nets: `only` as it is, if that is drawn already. undefined: it is nothing, or
  // too much
  async function alone(only, parts, nets, around) {
    const names = parts.length ? unique(parts) : nets.length ? await onNets(nets, around) : undefined;
    return names && (only && only.names.length === names.length && names.every(Picked.among(only.names)) ? only : { names, isOwn: true });
  }

  // The part with its neighbours: what else is on `nets`, or without them what is on all that lead out of it, but not on supplies
  // and not on nets with many. A text: why there is nothing more
  async function grown(only, nets, isSupply, around) {
    const { nets: all = [] } = await around(only.names, [], MANY + 1), open = all.filter(({ others }) => others > 0), asked = open.filter(nets ? ({ net }) => nets.includes(net) : ({ net, others }) => others <= FEW && !isSupply(net));
    const large = asked.find(({ others }) => others > MANY), more = unique(asked.flatMap(({ names }) => names));
    if (large) return `${large.net} leads to ${Words.whole(large.others)} more elements: too many to draw them all.`;
    if (!more.length) return nets ? "Nothing else is on it." : open.length ? `Only ${Words.names(open.map(({ net }) => net), 4)} ${open.length === 1 ? "leads" : "lead"} to more: supplies, and nets with many elements.` : "Nothing else is connected to these.";
    if (more.length > AT_ONCE) return `${Words.whole(more.length)} elements are connected to these: too many at once. A double click on a dashed pin draws what is on that one.`;
    return { names: unique([...only.names, ...more]), isOwn: true };
  }
  function without(only, names) {
    const isOut = Picked.among(names), left = only.names.filter((name) => !isOut(name));
    return left.length ? { names: left, isOwn: true } : undefined;
  }
  // The same part when the level was read again, or is another version. `nameIn`: the name that an element has there; `more`:
  // others that it has to show too
  function again(only, level, nameIn = (name) => name, more = []) {
    if (!only) return undefined;
    const there = level.count > level.elements.length ? undefined : new Set(level.elements.map((e) => e.name)), names = unique([...only.names.map(nameIn), ...more]).filter((name) => name && (!there || there.has(name)));
    return names.length ? { ...only, names } : undefined;
  }
  return { isLarge, roomFor, alone, grown, without, again };
})();
