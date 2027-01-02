// What changes in the drawing glides from where it was to where it is, so that the eye can follow
// it: parts by their names, wires by their nets. What is gone fades away on a sheet of its own
// behind the drawing. The drawing itself is complete at once, and only its picture moves: nothing
// has to wait for it, and the mouse ends it.
const Motion = (() => {
  const TIME = 300;
  const SHORT = 160;
  const LONG = 1400;
  const EASE = "cubic-bezier(0.3, 0, 0.1, 1)"; // ms
  const MARKS = ".halo, .badge, .chip, .spot"; // what lies behind or on a part, or beside it
  let moving = [];
  let behind;
  // the animations that run; the sheet of what is gone; what is to be done when it is over
  let after;
  // A drawing with more parts than this is there at once: it would not move, but jump some times.
  // It gets less when two movements in a row were slow (a busy machine, a remote screen), and more
  // when they are fast
  let most = 400;
  let slow = 0;

  const isWanted = () =>
    !document.body.classList.contains("vscode-reduce-motion") &&
    !matchMedia("(prefers-reduced-motion: reduce)").matches;
  const run = (node, frames, duration = TIME, more = {}) =>
    void moving.push(node.animate(frames, { duration, easing: EASE, ...more }));
  const fadeIn = (node, time = TIME) =>
    run(node, [{ opacity: 0 }, { opacity: 0, offset: 0.25 }, { opacity: 1 }], time);
  function end() {
    const all = moving;
    const act = after;
    moving = [];
    for (const one of all) one.cancel();
    if (behind) behind.remove();
    behind = after = undefined;
    if (act) act();
  }

  const css = ({ x, y, k }) => `translate(${x}px, ${y}px) scale(${k})`;
  const moved = ([x, y]) => `translate(${x}px, ${y}px)`;
  const numbers = (node, ...names) => names.map((name) => +node.getAttribute(name));
  const placeOf = (node) =>
    node.hasAttribute("transform")
      ? /translate\(([-\d.e]+),([-\d.e]+)\)/
          .exec(node.getAttribute("transform"))
          .slice(1)
          .map(Number)
      : node.tagName === "circle"
        ? numbers(node, "cx", "cy")
        : numbers(node, "x", "y");
  const isSame = (a, b) => a[0] === b[0] && a[1] === b[1];
  const less = (a, b) => [a[0] - b[0], a[1] - b[1]];
  const shift = (node, by) =>
    run(node, [{ transform: moved(by) }, { transform: moved([0, 0]) }], TIME, { composite: "add" });

  // What the eye sees now of a drawing with this view: `{ world, view, marks, places }`. While it
  // moves, `places` has where its parts are. Nothing moves after this
  function seen(world, view) {
    const now = { world, view, marks: [...world.querySelectorAll(MARKS)] };
    if (!moving.length) return now;
    const at = (node) => {
      const { a, e, f } = new DOMMatrix(getComputedStyle(node).transform);
      return { x: e, y: f, k: a };
    };
    now.places = new Map(
      [...world.querySelectorAll(".part[data-name]")]
        .filter((node) => node.getAnimations().length)
        .map((node) => {
          const { x, y } = at(node);
          return [node.dataset.name, [x, y]];
        }),
    );
    if (world.getAnimations().length) now.view = at(world);
    end();
    return now;
  }

  // ------------------------------------------------- another version of the same level

  const groupsOf = (nodes) => {
    const all = new Map();
    for (const node of nodes) {
      const { net } = node.dataset;
      if (all.has(net)) all.get(net).push(node);
      else all.set(net, [node]);
    }
    return all;
  };
  // Takes out of `list` the first one that `is` it, and out of its drawing
  function take(list, is) {
    const k = list.findIndex(is);
    const [one] = k < 0 ? [] : list.splice(k, 1);
    if (one) one.remove();
    return one;
  }

  // What is in both leaves the old drawing, so that only the rest of that fades away. The answer:
  // how far each part comes
  function parts(was, now, nameIn) {
    const others = new Map(
      [...now.world.querySelectorAll(".part[data-name]")].map((node) => [node.dataset.name, node]),
    );
    const shifts = new Map();
    const isOther = was.world !== now.world;
    for (const old of was.world.querySelectorAll(".part[data-name]")) {
      const own = old.dataset.name;
      const name = isOther ? now.drawing.drawnAs.get(nameIn(own)) || nameIn(own) : own;
      const node = others.get(name);
      if (!node) continue;
      const from = (was.places && was.places.get(own)) || placeOf(old);
      const to = placeOf(node);
      others.delete(name);
      if (isOther) old.remove();
      if (isSame(from, to)) continue;
      shifts.set(name, less(from, to));
      run(node, [{ transform: moved(from) }, { transform: moved(to) }]);
    }
    for (const node of others.values()) fadeIn(node);
    return shifts;
  }
  // A wire that stays is not touched, one with the same corners is bent, and any other one fades
  function wires(was, now) {
    const old = groupsOf(was.world.querySelectorAll(".wire[data-net]"));
    const d = (node) => node.getAttribute("d");
    const shapeOf = (node) => d(node).replace(/[-\d.]+/g, "0");
    for (const [net, nodes] of groupsOf(now.world.querySelectorAll(".wire[data-net]"))) {
      const left = old.get(net) || [];
      for (const node of nodes.filter((node) => !take(left, (one) => d(one) === d(node)))) {
        const like = take(left, (one) => shapeOf(one) === shapeOf(node));
        if (like) run(node, [{ d: `path("${d(like)}")` }, { d: `path("${d(node)}")` }]);
        else fadeIn(node);
      }
    }
  }
  // Supplies, pins, names and dots: when a net has as many as before, each of them glides to the
  // one that has its turn
  function names(was, now) {
    const byPlace = (a, b) => {
      const [x, y] = less(placeOf(a), placeOf(b));
      return x || y;
    };
    for (const kind of [
      ".supply[data-net]",
      ".port[data-net]",
      "text.net[data-net]",
      ".dot[data-net]",
    ]) {
      const old = groupsOf(was.world.querySelectorAll(kind));
      for (const [net, nodes] of groupsOf(now.world.querySelectorAll(kind))) {
        const left = (old.get(net) || []).sort(byPlace);
        const isPaired = left.length === nodes.length;
        for (const node of nodes.sort(byPlace)) {
          const to = placeOf(node);
          const one = take(left, (other) => isPaired || isSame(placeOf(other), to));
          if (!one) fadeIn(node);
          else if (!isSame(placeOf(one), to)) shift(node, less(placeOf(one), to));
        }
      }
    }
  }
  // What lies behind or on a part goes with it. The answer: those that are gone
  function marks(was, now, shifts) {
    const keyOf = (node) => `${node.dataset.on} ${node.getAttribute("class")}`;
    const left = was.marks.filter((node) => !now.world.contains(node));
    for (const node of now.world.querySelectorAll(MARKS)) {
      if (was.marks.includes(node)) continue;
      const one = take(left, (old) => keyOf(old) === keyOf(node));
      const by = shifts.get(node.dataset.on) || (one && less(placeOf(one), placeOf(node)));
      if (!one) {
        run(node, [{ opacity: 0 }, { opacity: 0, offset: 0.4 }, { opacity: 1 }], TIME * 1.6);
      }
      if (by && !isSame(by, [0, 0])) shift(node, by);
    }
    return left;
  }

  // ------------------------------------------------------- into a block, or out of it

  const onScreen = ({ x, y, width, height }, view) => ({
    x: x * view.k + view.x,
    y: y * view.k + view.y,
    width: Math.max(1, width * view.k),
    height: Math.max(1, height * view.k),
  });
  // The view with the zoom `k` that brings the middle of `box` to that of `frame`
  const viewFor = (box, frame, k) => ({
    k,
    x: frame.x + frame.width / 2 - (box.x + box.width / 2) * k,
    y: frame.y + frame.height / 2 - (box.y + box.height / 2) * k,
  });
  // The inside grows out of the box, or goes back into it. `outer` is the drawing that has the box
  function through(outer, inner, box, isInto, sheet) {
    const small = onScreen(box, outer.view);
    const whole = onScreen(inner.size, inner.view);
    const [w, height] = [sheet.clientWidth, sheet.clientHeight];
    const x = Math.max(0, whole.x);
    const y = Math.max(0, whole.y);
    const large = {
      x,
      y,
      width: Math.max(1, Math.min(w, whole.x + whole.width) - x),
      height: Math.max(1, Math.min(height, whole.y + whole.height) - y),
    }; // (of a large drawing only what is seen)
    const inBox = viewFor(
      inner.size,
      small,
      Math.min(small.width / inner.size.width, small.height / inner.size.height),
    );
    const near = viewFor(
      box,
      large,
      outer.view.k * Math.min(12, Math.max(large.width / small.width, large.height / small.height)),
    );
    // (the texts of both would lie one on the other: so one has nearly gone when the other one
    // comes)
    const way = (...frames) =>
      isInto
        ? frames
        : frames.reverse().map((one) => (one.offset ? { ...one, offset: 1 - one.offset } : one));
    run(
      inner.world,
      way(
        { transform: css(inBox), opacity: 0 },
        { opacity: 0, offset: 0.3 },
        { opacity: 1, offset: 0.9 },
        { transform: css(inner.view), opacity: 1 },
      ),
      TIME * 1.2,
    );
    run(
      outer.world,
      way(
        { transform: css(outer.view), opacity: 1 },
        { opacity: 0, offset: 0.55 },
        { transform: css(near), opacity: 0 },
      ),
      TIME * 1.2,
    );
  }
  const boxOf = ({ parts, drawnAs }, name) => {
    const drawn = drawnAs.get(name) || name;
    const p = parts.find((one) => one.name === drawn);
    return p && p.kind === "block" ? p : undefined;
  };

  // ---------------------------------------------------------------------- all of it

  // Does each part of a drawing glide on its own? (That is twice the work)
  const isEachOf = ({ parts }, way = {}) => way.nameIn !== undefined && 2 * parts.length <= most;
  // Glides from `was`, which `seen` has told, to `now`. Both have `{ world, drawing, size, view }`.
  // `way`: `{ nameIn }` for another version of the same level, `{ into }` a block of the old
  // drawing, `{ outOf }` one of the new drawing, or nothing: it is another place. `isDone`: the
  // marks that are gone stay for a moment. `act()` is called when it is over, whatever has ended it
  function glide(sheet, was, now, way = {}, act) {
    end();
    const isOther = was.world !== now.world;
    const isMoved = JSON.stringify(was.view) !== JSON.stringify(now.view);
    const count = Math.max(was.drawing.parts.length, now.drawing.parts.length);
    const isEach = isOther && isEachOf(was.drawing, way) && isEachOf(now.drawing, way);
    if (count > most) return act && act();
    const [outer, inner, box] =
      way.into !== undefined
        ? [was, now, boxOf(was.drawing, way.into)]
        : way.outOf !== undefined
          ? [now, was, boxOf(now.drawing, way.outOf)]
          : [];
    const rest = isOther ? was.world : make("g");
    if (isOther && box) through(outer, inner, box, outer === was, sheet);
    else if (isOther && !isEach) {
      fadeIn(now.world, SHORT);
      run(rest, [{ opacity: 1 }, { opacity: 0 }], SHORT);
    } else {
      const isRedrawn = isOther && was.drawing !== now.drawing;
      const shifts = isRedrawn || was.places ? parts(was, now, way.nameIn) : new Map();
      if (isRedrawn) wires(was, now);
      if (isRedrawn) names(was, now);
      const gone = marks(was, now, shifts);
      if (isOther && !isRedrawn) rest.replaceChildren(); // (the same drawing with other values)
      rest.append(...gone.filter((node) => !rest.contains(node)));
      if (isMoved) {
        for (const node of [now.world, rest]) {
          run(
            node,
            [{ transform: css(was.view) }, { transform: css(now.view) }],
            isOther ? TIME : 220,
          );
        }
      }
      if (rest.querySelector("path, rect, circle, text")) {
        run(
          rest,
          way.isDone
            ? [{ opacity: 1 }, { opacity: 1, offset: 0.4 }, { opacity: 0 }]
            : [{ opacity: 1 }, { opacity: 0 }],
          way.isDone ? LONG : TIME * 0.8,
        );
      }
      rest.setAttribute("transform", `translate(${now.view.x},${now.view.y}) scale(${now.view.k})`);
      rest.style.setProperty("--thick", now.world.style.getPropertyValue("--thick"));
    }
    after = act;
    if (!moving.length) return end();
    rest.removeAttribute("id");
    rest.style.opacity = 0; // (when its own animation is over, and another one is not)
    behind = make("svg", { class: "behind", "aria-hidden": "true" }, rest);
    sheet.before(behind);
    watch(moving, isEach ? 2 * count : count);
  }
  // Counts the pictures, and removes what is gone
  function watch(all, count) {
    const start = performance.now();
    let pictures = 0;
    const next = () => {
      if (moving !== all) return;
      pictures++;
      requestAnimationFrame(next);
    };
    requestAnimationFrame(next);
    Promise.all(all.map((one) => one.finished)).then(
      () => {
        if (moving !== all) return;
        const rate = (pictures * 1000) / (performance.now() - start); // pictures in a second
        slow = rate < 12 ? slow + 1 : 0;
        if (slow > 1) most = Math.min(most, 0.7 * count);
        else if (rate > 30 && 2 * count > most) most *= 1.5;
        end();
      },
      () => {},
    ); // (it was ended before)
  }

  return {
    isWanted,
    isMoving: () => moving.length > 0,
    isEach: isEachOf,
    most: () => most,
    seen,
    glide,
    end,
  };
})();
