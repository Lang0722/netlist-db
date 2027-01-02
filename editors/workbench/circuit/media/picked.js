// What is selected in a level: the page, the plugin and the agent all have it in this form. Nothing
// is undefined, one element is `{ part }`, one net is `{ net }`, and several things are `{ parts:
// [names], nets: [names] }`. What is one thing is always written as one, so the same selection is
// always written in the same way.
const Picked = (() => {
  const unique = (all) => [...new Set(all)];
  // Whether a name is in `all`. (A table can select 50 000 devices at once: to look through all of
  // them for each one would take seconds)
  const among = (all) => {
    const names = new Set(all);
    return (name) => names.has(name);
  };
  const partsOf = (what) =>
    !what ? [] : what.parts || (what.part !== undefined ? [what.part] : []);
  const netsOf = (what) => (!what ? [] : what.nets || (what.net !== undefined ? [what.net] : []));
  function of(parts, nets = []) {
    const all = [unique(parts), unique(nets)];
    const sum = all[0].length + all[1].length;
    return sum > 1
      ? { parts: all[0], nets: all[1] }
      : all[0].length
        ? { part: all[0][0] }
        : sum
          ? { net: all[1][0] }
          : undefined;
  }
  const isGroup = (what) => partsOf(what).length + netsOf(what).length > 1;
  const has = (what, one) =>
    partsOf(one).every(among(partsOf(what))) && netsOf(one).every(among(netsOf(what)));
  // With `one` as well; or without it, if all of it is there already
  function toggled(what, one) {
    if (!has(what, one)) {
      return of([...partsOf(what), ...partsOf(one)], [...netsOf(what), ...netsOf(one)]);
    }
    const [isPart, isNet] = [among(partsOf(one)), among(netsOf(one))];
    return of(
      partsOf(what).filter((name) => !isPart(name)),
      netsOf(what).filter((name) => !isNet(name)),
    );
  }
  // The same when the level was read again, or is another version. `nameIn`: the name that an
  // element has there, or nothing if it is gone
  const again = (what, nameIn) => of(partsOf(what).map(nameIn).filter(Boolean), netsOf(what));
  return { of, partsOf, netsOf, isGroup, among, has, toggled, again };
})();
if (typeof module !== "undefined") module.exports = Picked;
