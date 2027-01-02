// What is different, and lies outside of the window: at each edge of the drawing that has some of
// it behind it a sign says how much it is. It points to the nearest one, and a click on it goes
// there. canvas.js asks for that anew after each movement, so it is a matter of microseconds.
const Edges = (() => {
  const GAP = 8;
  const HIGH = 24;
  const SIZE = 12;
  const MORE = 38; // px: around a sign, its height, its text, and what it has beside that
  const WHERE = { left: "on the left", right: "on the right", top: "above", bottom: "below" };
  const isOver = ([a, b, c, d], [x0, y0, x1, y1]) => c > x0 && d > y0 && a < x1 && b < y1;

  // The places where something is different, as `Chips.of` tells it: `[{ name, is: "new" | "gone" |
  // "changed", count: so many elements, room, what: what to select there }]`. What is gone has
  // nothing that could be selected. `roomOf(mark)`: where it is. (What only the schematic in
  // Virtuoso does not have, "added", is no change)
  function placesOf({ marks, chips }, roomOf) {
    const told = new Map();
    for (const { part, left, elements } of chips) {
      const name = part ?? left;
      if (name !== undefined) told.set(name, new Set([...(told.get(name) || []), ...elements]));
    }
    const ofMark = (one) => {
      const { part, left, is } = one;
      const name = part ?? left;
      const elements = told.get(name);
      return {
        name,
        is: is === "new" || is === "gone" ? is : "changed",
        count: (elements && elements.size) || 1,
        room: roomOf(one),
        what: part === undefined ? undefined : { part },
      };
    };
    return [
      ...marks.filter(({ is }) => is !== "added").map(ofMark),
      ...chips
        .filter(({ net, room }) => net !== undefined && room)
        .map(({ elements, room }) => ({
          name: Words.names(elements, 2),
          is: "gone",
          count: elements.length,
          room,
        })),
    ];
  }

  // What of it lies outside of `seen`, a room of the drawing: `{ right: { count, several, is, near,
  // along }, … }`. Each place belongs to the edge where a line leaves the window that leads there
  // from its middle. `near`: the nearest one; `along`: where its line goes through the edge, 0 … 1
  function outside(places, seen) {
    const [x0, y0, x1, y1] = seen;
    const [wide, high, x, y] = [(x1 - x0) / 2, (y1 - y0) / 2, (x0 + x1) / 2, (y0 + y1) / 2];
    const all = {};
    for (const one of places) {
      const [a, b, c, d] = one.room;
      if (isOver(one.room, seen)) continue;
      const dx = ((a + c) / 2 - x) / wide;
      const dy = ((b + d) / 2 - y) / high;
      const isAside = Math.abs(dx) > Math.abs(dy);
      const side = isAside ? (dx < 0 ? "left" : "right") : dy < 0 ? "top" : "bottom";
      const far = Math.hypot(Math.max(x0 - c, a - x1, 0), Math.max(y0 - d, b - y1, 0));
      const own = (all[side] ||= { count: 0, several: 0, is: one.is, far: Infinity });
      own.count += one.count;
      own.several++;
      if (own.is !== one.is) own.is = "changed";
      if (far < own.far) {
        Object.assign(own, {
          far,
          near: one,
          along: 0.5 + (isAside ? dy / Math.abs(dx) : dx / Math.abs(dy)) / 2,
        });
      }
    }
    return all;
  }

  // The upper left corner of a sign that is `w` wide, in a window of this size: at its edge, as
  // near to `along` as it can be without lying on what is there already (`taken`, rooms in px of
  // the window). If it has no room at the edge, it is farther in
  function placeOf(side, along, w, { width, height }, taken) {
    const isAside = side === "left" || side === "right";
    const [long, own, deep, thick] = isAside ? [height, HIGH, width, w] : [width, w, height, HIGH];
    const isFirst = side === "left" || side === "top";
    const roomAt = (at, far) => {
      const from = isFirst ? far : deep - thick - far;
      const [x, y] = isAside ? [from, at] : [at, from];
      return [x, y, x + w, y + HIGH];
    };
    const between = (at) => Math.max(GAP, Math.min(long - own - GAP, at));
    const first = between(along * long - own / 2);
    const near = (a, b) => Math.abs(a - first) - Math.abs(b - first);
    const ends = taken
      .flatMap(([a, b, c, d]) => (isAside ? [b - own - GAP, d + GAP] : [a - own - GAP, c + GAP]))
      .filter((at) => at === between(at))
      .sort(near);
    const isFree = (room) => !taken.some((one) => isOver(one, room));
    const at = [first, ...ends].find((at) => isFree(roomAt(at, GAP)));
    if (at !== undefined) return roomAt(at, GAP);
    const inner = taken
      .map(([a, b, c, d]) =>
        side === "left" ? c : side === "top" ? d : side === "right" ? width - a : height - b,
      )
      .sort((a, b) => a - b)
      .find((far) => isFree(roomAt(first, far + GAP)));
    return roomAt(first, inner === undefined ? GAP : inner + GAP);
  }

  // The signs, as buttons in `box`. `go(place)`: the person wants to go there
  function signsOf(box, go) {
    const signs = Object.keys(WHERE).map((side) => {
      const words = h("span");
      const node = h(
        "button.edge",
        { hidden: true, onclick: () => go(sign.near) },
        side === "left" ? [icon("up"), words] : [words, icon("up")],
      );
      const sign = { side, node, words };
      return sign;
    });
    box.append(...signs.map(({ node }) => node));
    // `all`: what `outside` has answered; `taken`: as in `placeOf`
    return function show(all, size, taken) {
      const lie = [...taken];
      for (const sign of signs) {
        const { side, node } = sign;
        const one = all[side];
        if (node.hidden !== !one) node.hidden = !one;
        if (!one) continue;
        const { near, count, several, is, along } = one;
        const text = several > 1 ? Words.some(count, "change") : near.name;
        const title = `${several > 1 ? "These are" : "It is"} ${WHERE[side]}, outside of the window. Click: go to ${several > 1 ? `the nearest one, ${near.name}` : "it"}`;
        if (sign.text !== text) {
          sign.words.textContent = sign.text = text;
          node.style.width = `${(sign.width = Math.min(220, Math.ceil(Schematic.style.measure(text, SIZE)) + MORE))}px`;
        }
        if (sign.title !== title) node.title = sign.title = title;
        if (sign.is !== is) node.className = `edge ${side} ${(sign.is = is)}`;
        const room = placeOf(side, along, sign.width, size, lie);
        const at = `translate(${Math.round(room[0])}px, ${Math.round(room[1])}px)`;
        if (sign.at !== at) node.style.transform = sign.at = at;
        sign.near = near;
        lie.push(room);
      }
    };
  }

  return { placesOf, outside, placeOf, signsOf, HIGH, GAP };
})();
