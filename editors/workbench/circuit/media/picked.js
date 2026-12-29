// What is selected in a level: the page, the plugin and the agent all have it in this form. Nothing is undefined, one element is
// `{ part }`, one net is `{ net }`, and several things are `{ parts: [names], nets: [names] }`. What is one thing is always
// written as one, so the same selection is always written in the same way.
const Picked = (() => {
  const unique = (all) => [...new Set(all)];
  const partsOf = (what) => (!what ? [] : what.parts || (what.part !== undefined ? [what.part] : []));
  const netsOf = (what) => (!what ? [] : what.nets || (what.net !== undefined ? [what.net] : []));
  function of(parts, nets = []) {
    const all = [unique(parts), unique(nets)], sum = all[0].length + all[1].length;
    return sum > 1 ? { parts: all[0], nets: all[1] } : all[0].length ? { part: all[0][0] } : sum ? { net: all[1][0] } : undefined;
  }
  const isGroup = (what) => partsOf(what).length + netsOf(what).length > 1;
  const has = (what, one) => partsOf(one).every((name) => partsOf(what).includes(name)) && netsOf(one).every((name) => netsOf(what).includes(name));
  // With `one` as well; or without it, if all of it is there already
  function toggled(what, one) {
    const [parts, nets] = [partsOf(one), netsOf(one)];
    return has(what, one) ? of(partsOf(what).filter((name) => !parts.includes(name)), netsOf(what).filter((name) => !nets.includes(name))) : of([...partsOf(what), ...parts], [...netsOf(what), ...nets]);
  }
  return { of, partsOf, netsOf, isGroup, has, toggled };
})();
if (typeof module !== "undefined") module.exports = Picked;
