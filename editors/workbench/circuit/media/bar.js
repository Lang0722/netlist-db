// How the buttons above the drawing fit into the window: which of them have their names, and where these stand (page.js, page.css).
const Bar = (() => {
// Their pictures do not say what they show, so they keep their names as long as there is any place for them. Of the other ones everybody knows the picture
const NAMED = ["checks", "devices", "point", "text", "history", "virtuoso", "copied", "pictures"], KNOWN = ["open", "up", "fit"];
const WAYS = [ // from a wide window to a narrow one: `{ classes: those of the bar, names: the buttons that have them }`
  { classes: "", names: [...NAMED, ...KNOWN] }, // each name is beside its picture
  { classes: "", names: NAMED },
  { classes: "low", names: NAMED }, // below it
  { classes: "low tight", names: NAMED }, // without the small things
  { classes: "low tight folded", names: NAMED }, // and in two rows
  { classes: "tight folded", names: [] },
];
// Takes the first one that has enough room. `show` makes the bar like that, and `isFull` tells that it has not
function fit(show, isFull) {
  const last = WAYS.length - 1, k = WAYS.findIndex((way, k) => { show(way); return k === last || !isFull(); });
  return WAYS[k];
}

return { fit, WAYS, NAMED, KNOWN };
})();
