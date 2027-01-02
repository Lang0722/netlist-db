// The colours of the nets that are followed. One alone has the colour of all that lights up
// (`--lit`). Of several each has its own: in the drawing, in the label that names them, and in the
// lists of the panel. It keeps it in every level, and as long as several are followed, whatever
// else comes and goes.
//
// There are four colours (page.css, and `print` for a picture). They are far apart, also for a
// person who does not see all of them, and none of them means something else in the drawing: a
// wire, a device, a change, a check or a voltage (test/hues.test.js). The fifth net begins with the
// first one again, and has broken lines.
const Hues = (() => {
  const COLOURS = 4;
  const ALL = 2 * COLOURS;
  const BAND = 12; // px of the drawing: so long is each colour in a wire that has several
  const colourOf = (hue) => ((hue - 1) % COLOURS) + 1;
  const unique = (all) => [...new Set(all)];

  // Gives each net a number, 1 … 8. `all`: for each net its keys, which are the same in every
  // level; a bus has those of all its nets. `was`: the last answer. The answer has the numbers by
  // the keys, and by `entry` that of a bus as a whole: one of its nets can be followed beside it,
  // in another colour
  const entry = (keys) => keys.join("\n");
  function give(all, was = new Map()) {
    const own =
      all.length > 1
        ? all.map((keys) => was.get(entry(keys)) ?? was.get(keys.find((key) => was.has(key))))
        : [1];
    // (two nets that were followed as one bus had the same: only the first of them keeps it)
    const hues = own.map((hue, k) => (own.indexOf(hue) === k ? hue : undefined));
    const uses = Array.from({ length: ALL }, (_, k) => hues.filter((hue) => hue === k + 1).length);
    for (const [k, hue] of hues.entries()) {
      if (hue) continue;
      hues[k] = uses.indexOf(Math.min(...uses)) + 1;
      uses[hues[k] - 1]++;
    }
    const ofNets = new Map(
      [...all.keys()]
        .sort((a, b) => all[b].length - all[a].length)
        .flatMap((k) => all[k].map((key) => [key, hues[k]])),
    ); // (a net that is followed beside its bus has its own)
    for (const [k, keys] of all.entries()) ofNets.set(entry(keys), hues[k]);
    return ofNets;
  }

  // The class of what has these numbers; "": it is as all that lights up. The wire of a bus can
  // have several: one for each of its nets that are followed
  function classOf(hues) {
    const colours = unique(hues.map(colourOf)).sort();
    return colours.length > 1
      ? `hues-${colours.join("-")}`
      : hues.length && hues[0] > 1
        ? `hue-${hues[0]}`
        : "";
  }
  // What the drawing needs for those with several: their colours follow each other along the wire.
  // undefined: it needs nothing
  function bandsOf(classes) {
    const all = classes
      .filter((cls) => cls.startsWith("hues-"))
      .map((cls) => [cls, cls.split("-").slice(1)]);
    return all.length
      ? make(
          "defs",
          { id: "bands" },
          make(
            "style",
            {},
            all
              .map(([cls, [first]]) => `.${cls} { --lit: url(#${cls}) var(--lit-${first}); }`)
              .join("\n"),
          ),
          ...all.map(([cls, colours]) => {
            const n = colours.length;
            const end = (BAND * n) / 2;
            return make(
              "linearGradient",
              {
                id: cls,
                gradientUnits: "userSpaceOnUse",
                spreadMethod: "repeat",
                x1: 0,
                y1: 0,
                x2: end,
                y2: end,
              },
              ...colours.flatMap((colour, k) =>
                [k, k + 1].map((at) =>
                  make("stop", { offset: at / n, style: `stop-color: var(--lit-${colour})` }),
                ),
              ),
            );
          }),
        )
      : undefined;
  }
  // The same beside a name in the page: the background of a line that goes to the `side`
  function signOf(hues, side) {
    const colours = unique(hues.map(colourOf));
    const n = colours.length;
    const colour = (k) => `var(--lit-${colours[k]})`;
    return n === 1 && hues[0] > COLOURS
      ? `repeating-linear-gradient(to ${side}, ${colour(0)} 0 5px, transparent 5px 8px)`
      : `linear-gradient(to ${side}, ${colours.map((_, k) => `${colour(k)} ${(100 * k) / n}% ${(100 * (k + 1)) / n}%`).join(", ")})`;
  }

  const BROKEN = ":is(.hue-5, .hue-6, .hue-7, .hue-8)";
  const css = `
.hue-2, .hue-6 { --lit: var(--lit-2); }
.hue-3, .hue-7 { --lit: var(--lit-3); }
.hue-4, .hue-8 { --lit: var(--lit-4); }
${BROKEN}.wire, ${BROKEN} .wire, ${BROKEN}.port:not(.copied *) path { stroke-dasharray: calc(8px * var(--thick, 1)) calc(7px * var(--thick, 1)); } /* (the pins of Virtuoso are too small for it) */
`;
  // (on white)
  const print = "--lit-1: #e07b00; --lit-2: #00838f; --lit-3: #b0005f; --lit-4: #000000;";

  return { give, entry, classOf, bandsOf, signOf, css, print, COLOURS, ALL };
})();
