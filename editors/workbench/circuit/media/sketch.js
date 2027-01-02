// What a large drawing looks like from afar. Nobody can read its texts then, but all of it is seen
// at once, and ten thousand devices are a hundred thousand nodes: a browser needs half a second for
// each step of the zoom. So the lines of what stands side by side become one long path for each
// kind of line. The paths have the classes of the nodes that they stand for, and so the same look.
const Sketch = (() => {
  const round = (v) => Math.round(v * 100) / 100 + 0;

  // How a node lies in the one around it: six numbers, as in `matrix()`
  const times = ([a, b, c, d, e, f], [g, h, i, j, k, l]) => [
    a * g + c * h,
    b * g + d * h,
    a * i + c * j,
    b * i + d * j,
    a * k + c * l + e,
    b * k + d * l + f,
  ];
  const LIES = {
    translate: (x, y) => [1, 0, 0, 1, x, y],
    rotate(angle, x = 0, y = 0) {
      const [s, c] = [Math.sin, Math.cos].map((f) => f((angle * Math.PI) / 180));
      return [c, s, -s, c, x - c * x + s * y, y - s * x - c * y];
    },
  };
  const lieOf = (text) =>
    [...text.matchAll(/(\w+)\(([^)]*)\)/g)]
      .map(([, name, numbers]) => LIES[name](...numbers.split(/[ ,]+/).map(Number)))
      .reduce(times);

  // A path as steps, each from the point before: after `M x y` it can stand at any place. (Its own
  // first step is from 0, 0)
  const NUMBERS = { m: 2, l: 2, h: 1, v: 1, a: 7, z: 0 };
  function stepsOf(path, lie) {
    let steps = "";
    let [x, y, last] = [0, 0, [0, 0]];
    // where it is, before and after it is turned; and where this piece of it began
    let start = [x, y, last];
    for (const [, command, text] of path.matchAll(/([a-z])([^a-z]*)/gi)) {
      const all = (text.match(/-?[\d.]+/g) || []).map(Number);
      const kind = command.toLowerCase();
      const isStep = command === kind;
      const size = NUMBERS[kind];
      if (kind === "z") {
        steps += "z";
        [x, y, last] = start;
        continue;
      }
      for (let k = 0; k < all.length; k += size) {
        const [u, v] =
          kind === "h"
            ? [all[k], isStep ? 0 : y]
            : kind === "v"
              ? [isStep ? 0 : x, all[k]]
              : all.slice(k + size - 2, k + size);
        [x, y] = isStep ? [x + u, y + v] : [u, v];
        const next = [
          round(lie[0] * x + lie[2] * y + lie[4]),
          round(lie[1] * x + lie[3] * y + lie[5]),
        ];
        const isStart = kind === "m" && k === 0;
        steps +=
          (kind === "a"
            ? `a${all[k]} ${all[k + 1]} ${round(all[k + 2] + (Math.atan2(lie[1], lie[0]) * 180) / Math.PI)} ${all[k + 3]} ${all[k + 4]} `
            : isStart
              ? "m"
              : "l") + `${round(next[0] - last[0])} ${round(next[1] - last[1])}`;
        last = next;
        if (isStart) start = [x, y, last];
      }
    }
    return steps;
  }

  const rectOf = (x, y, w, h, r = 0) =>
    r
      ? `M${x + r} ${y}h${w - 2 * r}a${r} ${r} 0 0 1 ${r} ${r}v${h - 2 * r}a${r} ${r} 0 0 1 ${-r} ${r}h${2 * r - w}a${r} ${r} 0 0 1 ${-r} ${-r}v${2 * r - h}a${r} ${r} 0 0 1 ${r} ${-r}Z`
      : `M${x} ${y}h${w}v${h}h${-w}Z`;
  const PATHS = {
    // `n(name)`: a number that the node has, or 0
    path: (n, node) => node.getAttribute("d"),
    rect: (n) => rectOf(n("x"), n("y"), n("width"), n("height"), n("rx")),
    circle: (n) =>
      `M${n("cx") - n("r")} ${n("cy")}a${n("r")} ${n("r")} 0 1 0 ${2 * n("r")} 0a${n("r")} ${n("r")} 0 1 0 ${-2 * n("r")} 0Z`,
  };
  // The lines of a node, from the place where it stands: `classes`, of all that is around each and
  // its own, `style`, and `steps`. `level`: which of the classes is that of what lights up with a
  // net; undefined: none. `isGround`: it is what a part has behind it
  function linesOf(node, [left, top] = [0, 0]) {
    const lines = [];
    (function look(one, around, lie, level) {
      const own = one.getAttribute("class") || "";
      const turn = one.getAttribute("transform");
      const classes = [...around, own];
      const now = turn ? times(lie, lieOf(turn)) : lie;
      const at = one.getAttribute("data-net") === null ? level : around.length;
      if (one.tagName === "g") for (const child of one.children) look(child, classes, now, at);
      const path = PATHS[one.tagName] && PATHS[one.tagName]((name) => +one.getAttribute(name), one);
      if (path) {
        lines.push({
          classes,
          style: one.getAttribute("style") || undefined,
          level: at,
          isGround: own === "hit",
          steps: stepsOf(path, now),
        });
      }
    })(node, [], [1, 0, 0, 1, -left, -top]);
    return lines;
  }

  // All of these as few paths. `all`: `[lines, [x, y]]` for each thing, the lines and its place.
  // What is filled lies behind the rest
  const depthOf = ({ classes }) => {
    const own = ` ${classes[classes.length - 1]} `;
    return own.includes(" back ") ? 0 : own.includes(" hit ") ? 1 : own.includes(" box ") ? 2 : 3;
  };
  function pathsOf(all) {
    const paths = new Map();
    for (const [lines, [x, y]] of all) {
      for (const line of lines) {
        const key = (line.key ??= `${line.classes.join("|")}|${line.style}`);
        if (!paths.has(key)) paths.set(key, { ...line, d: [] });
        paths.get(key).d.push(`M${x} ${y}${line.steps}`);
      }
    }
    return [...paths.values()]
      .sort((a, b) => depthOf(a) - depthOf(b))
      .map(({ classes, style, d }) =>
        classes
          .slice(0, -1)
          .reduceRight(
            (inner, cls) => make("g", { class: cls || undefined }, inner),
            make("path", { d: d.join(""), class: classes[classes.length - 1] || undefined, style }),
          ),
      );
  }

  return { linesOf, pathsOf, rectOf, stepsOf };
})();
