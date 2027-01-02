// What is in the window or near it. For a browser a drawing of some thousand devices is a lot: to
// make them all, and to look for the style of each, takes it seconds in which it does not answer.
// But one sees a hundred of them. So a large drawing is cut into squares, and only what stands in
// those that the window touches is there.
const Pieces = (() => {
  // The squares that a room touches. A room is [x, y, u, v], two of its corners
  function keysOf([x, y, u, v], size) {
    const [left, top, right, bottom] = [
      Math.min(x, u),
      Math.min(y, v),
      Math.max(x, u),
      Math.max(y, v),
    ].map((n) => Math.floor(n / size));
    const all = [];
    for (let k = left; k <= right; k++) for (let n = top; n <= bottom; n++) all.push(k * 65536 + n);
    return all;
  }

  return class {
    // `size`: the side of a square, in px of the drawing. `come(one)` and `go(one)` are called when
    // a thing gets there, or away from there
    constructor(size, come, go) {
      Object.assign(this, { size, come, go, things: new Map(), there: new Set() });
    } // `things`: by their squares; `there`: the squares that are there

    // `one` has `rooms`, those that it takes: a wire has one for each of its runs. It is there at
    // once, if one of its squares is
    add(one) {
      one.count = 0; // (how many of its squares are there)
      for (const key of this.keysOf(one.rooms)) {
        if (this.things.has(key)) this.things.get(key).push(one);
        else this.things.set(key, [one]);
        if (this.there.has(key) && !one.count++) this.come(one);
      }
    }
    keysOf(rooms) {
      return new Set(rooms.flatMap((room) => keysOf(room, this.size)));
    }
    // All that takes this point
    at(x, y) {
      return (this.things.get(keysOf([x, y, x, y], this.size)[0]) || []).filter((one) =>
        one.rooms.some(
          ([a, b, c, d]) =>
            x >= Math.min(a, c) &&
            x <= Math.max(a, c) &&
            y >= Math.min(b, d) &&
            y <= Math.max(b, d),
        ),
      );
    }

    // From now on what is in one of these rooms is there, and nothing else
    show(rooms) {
      this.reach(new Set([...this.keysOf(rooms)].filter((key) => this.things.has(key))));
    }
    showAll() {
      this.reach(new Set(this.things.keys()));
    }
    reach(next) {
      for (const key of next) {
        if (this.there.has(key)) continue;
        this.there.add(key);
        // (that can add others, as a block does with its pins)
        for (const one of [...this.things.get(key)]) if (!one.count++) this.come(one);
      }
      for (const key of this.there) {
        if (next.has(key)) continue;
        this.there.delete(key);
        for (const one of this.things.get(key)) if (!--one.count) this.go(one);
      }
    }
  };
})();
