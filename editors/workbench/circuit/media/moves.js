// How far the wheel and the arrow keys move the drawing: only the numbers. canvas.js moves it.
const Moves = (() => {
  // ----------------------------------------------------------------- the wheel

  const WHEEL = 0.0015;
  const FINGERS = 0.01;
  // so much the zoom changes (its logarithm) with each px of a wheel, and of two fingers on a
  // touchpad that go apart; px of a notch
  const NOTCH = 120;
  // What a turn of the wheel does: `{ by }`, so many times as large the drawing gets, or `{ x }`,
  // so many px the window goes to the right.
  //
  // With Ctrl it comes from two sources. The browser tells two fingers that go apart or together as
  // a wheel with Ctrl, a few px at a time, and the drawing has to follow them. With the key itself
  // (`isHeld`) it is a wheel, and a notch of it zooms as without the key. Where nobody knows of the
  // key, because the keyboard is elsewhere, its size tells which one it is: no turn of fingers does
  // more than a notch. `isAside`: the turn just before this one went to the side. (Fingers do not
  // go straight, so what they have begun with goes on)
  function turn({ deltaX, deltaY, ctrlKey, shiftKey }, isHeld, isAside) {
    const [x, y] = [Math.abs(deltaX), Math.abs(deltaY)];
    const zoom = (much) => ({ by: Math.exp(-Math.sign(deltaY) * much) });
    if (ctrlKey) {
      return zoom(isHeld ? WHEEL * y : Math.max(WHEEL * y, Math.min(FINGERS * y, WHEEL * NOTCH)));
    }
    if (shiftKey) return { x: x > y ? deltaX : deltaY };
    return x * (isAside === undefined ? 1 : isAside ? 2 : 0.5) > y
      ? { x: deltaX }
      : zoom(WHEEL * y);
  }

  // ------------------------------------------------------------ the arrow keys

  const STEP = 0.2;
  const SPEED = 1.2;
  // of the window: for each press, in a second while the key is held, and after that
  const REST = 0.015;
  const SOFT = 100;
  const WAIT = 250;
  // ms: how softly it stops; until a key that is held goes on where nothing glides; and no finger
  // lets a key go for so short a time
  const AGAIN = 30;

  // Left and right, or up and down. A press goes a step, and who holds the key goes on evenly,
  // without a halt when the step is over: so it does not wait for the keyboard to repeat the key,
  // nor move as often as that does. `isSoft`: it glides to the end of the step
  class Push {
    constructor(isSoft) {
      Object.assign(this, { isSoft, way: 0, last: 0, left: 0, time: 0, up: 0 });
    } // `way`: -1 or 1, a key is held; `last`: the one before; `left`: how far it still goes; `time`, `up`: since when it is held, and since when it is not
    press(way) {
      // (over a remote screen a key that is held can come as many presses, one right after the
      // other)
      const isHeld = way === this.last && this.up < AGAIN;
      if (!isHeld) {
        Object.assign(this, { left: way * STEP + (this.left * way > 0 ? this.left : 0), time: 0 });
      } // (several quick ones go as many steps)
      Object.assign(this, { way, last: way, up: 0 });
    }
    // The key is up. `way`: the one that is still held, or 0
    release(way) {
      this.way = way;
    }
    // How far it goes in the next `ms`, in parts of the window
    next(ms) {
      const { way, left, isSoft } = this;
      const even = (way * SPEED * ms) / 1000;
      if (way) this.time += ms;
      else this.up += ms;
      if (!isSoft) {
        this.left = 0;
        return left || (this.time > WAIT ? even : 0);
      }
      if (way) {
        this.left = way * Math.max(REST, way * (left - even));
        return even;
      }
      const by = Math.abs(left) < 0.001 ? left : left * (1 - Math.exp(-ms / SOFT));
      this.left -= by;
      return by;
    }
    get isOver() {
      return !this.way && !this.left && this.up >= AGAIN;
    }
  }

  // `at`, and `by` more, but not beyond `from` and `to`. What is beyond them already can only come
  // back
  const within = (at, by, from, to) =>
    by > 0 ? Math.max(at, Math.min(at + by, to)) : Math.min(at, Math.max(at + by, from));

  return { turn, Push, within };
})();
