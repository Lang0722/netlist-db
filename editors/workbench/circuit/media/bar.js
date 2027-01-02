// How the buttons above the drawing fit into the window: which of them have their names (page.js,
// page.css).
const Bar = (() => {
  // The picture of the checks does not say what it shows, so it keeps its name the longest
  const NAMED = ["checks"];
  const KNOWN = ["virtuoso", "ask"];
  const WAYS = [
    // from a wide window to a narrow one: `{ classes: those of the bar, names: the buttons that
    // have them }`
    { classes: "", names: [...NAMED, ...KNOWN] },
    { classes: "", names: NAMED },
    { classes: "tight", names: NAMED }, // the field is smaller
    { classes: "tight", names: [] },
    { classes: "tight short", names: [] }, // and of the path only the end
  ];
  // Takes the first one that has enough room. `show` makes the bar like that, and `isFull` tells
  // that it has not
  function fit(show, isFull) {
    const last = WAYS.length - 1;
    const k = WAYS.findIndex((way, k) => {
      show(way);
      return k === last || !isFull();
    });
    return WAYS[k];
  }

  return { fit, WAYS, NAMED, KNOWN };
})();
