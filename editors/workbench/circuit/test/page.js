// The page without a browser, for the tests of what the mouse and the keys do there: all of its
// scripts (../media/page.html) on a document that knows only what they ask it for. Nothing is laid
// out or painted: a test says how large things are and when the next picture comes, and answers as
// the plugin and the engine would.
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const { asker } = require("./asker");
const { elk } = require("./shown");

const media = path.join(__dirname, "../media");
const read = (name) => fs.readFileSync(path.join(media, name), "utf8");
const HTML = read("page.html");

// ------------------------------------------------------------------- a document

// `.part[data-name]`, `button:not(:disabled)`, `#bands > linearGradient`, `#sheet .selected`, and
// several with commas
const ONE =
  /#([\w-]+)|\.([\w-]+)|\[([\w-]+)(?:(\$?=)"?([^\]"]*)"?)?\]|:not\(([^)]+)\)|:(\w+)|([\w-]+)/g;
const IS = {
  disabled: (node) => node.hasAttribute("disabled"),
  enabled: (node) => !node.hasAttribute("disabled"),
};
const fits = (node, text) =>
  [...text.matchAll(ONE)].every(([, id, cls, name, sign, value, not, state, tag]) =>
    id
      ? node.id === id
      : cls
        ? node.classList.contains(cls)
        : not
          ? !fits(node, not)
          : state
            ? IS[state](node)
            : tag
              ? node.tagName.toLowerCase() === tag.toLowerCase()
              : sign === undefined
                ? node.hasAttribute(name)
                : sign === "="
                  ? node.getAttribute(name) === value
                  : (node.getAttribute(name) || "").endsWith(value),
  );
function isIn(node, steps) {
  const last = steps.at(-1);
  const before = steps.slice(0, -1);
  if (!fits(node, last)) return false;
  if (!before.length) return true;
  if (before.at(-1) === ">") {
    return node.parentNode !== null && isIn(node.parentNode, before.slice(0, -1));
  }
  for (let one = node.parentNode; one; one = one.parentNode) if (isIn(one, before)) return true;
  return false;
}
const isOneOf = (node, selector) =>
  selector.split(",").some((one) => isIn(node, one.trim().split(/\s+/)));

class Element {
  constructor(page, tagName) {
    const own = new Map();
    const style = {};
    const classes = () => (own.get("class") || "").split(" ").filter(Boolean);
    const write = (all) => {
      own.set("class", [...new Set(all)].join(" "));
    };
    Object.defineProperties(style, {
      setProperty: {
        value: (name, value) => {
          style[name] = String(value);
        },
      },
      getPropertyValue: { value: (name) => style[name] ?? "" },
    });
    Object.assign(this, {
      page,
      tagName,
      own,
      style,
      childNodes: [],
      parentNode: null,
      acts: [],
      scrollTop: 0,
    });
    this.dataset = new Proxy(
      {},
      {
        get: (_, name) => own.get(`data-${String(name)}`),
        set: (_, name, value) => {
          own.set(`data-${name}`, String(value));
          return true;
        },
        deleteProperty: (_, name) => {
          own.delete(`data-${name}`);
          return true;
        },
      },
    );
    this.classList = {
      contains: (name) => classes().includes(name),
      add: (...names) => write([...classes(), ...names]),
      remove: (...names) => write(classes().filter((one) => !names.includes(one))),
      toggle(name, is = !classes().includes(name)) {
        if (is) this.add(name);
        else this.remove(name);
        return is;
      },
    };
  }
  get id() {
    return this.own.get("id") || "";
  }
  get className() {
    return this.own.get("class") || "";
  }
  set className(text) {
    this.own.set("class", text);
  }
  get hidden() {
    return this.own.has("hidden");
  }
  set hidden(is) {
    if (is) this.own.set("hidden", "");
    else this.own.delete("hidden");
  }
  set disabled(is) {
    if (is) this.own.set("disabled", "");
    else this.own.delete("disabled");
  }
  get title() {
    return this.own.get("title") || "";
  }
  set title(text) {
    this.own.set("title", text);
  }
  getAttribute(name) {
    return this.own.has(name) ? this.own.get(name) : null;
  }
  setAttribute(name, value) {
    this.own.set(name, String(value));
  }
  hasAttribute(name) {
    return this.own.has(name);
  }
  removeAttribute(name) {
    this.own.delete(name);
  }

  // (a text is no node of its own here, only a string)
  get children() {
    return this.childNodes.filter((one) => one instanceof Element);
  }
  get textContent() {
    return this.childNodes.map((one) => (one instanceof Element ? one.textContent : one)).join("");
  }
  set textContent(text) {
    this.replaceChildren(String(text));
  }
  get isConnected() {
    for (let one = this; one; one = one.parentNode) {
      if (one === this.page.document.body) return true;
    }
    return false;
  }
  contains(node) {
    for (let one = node; one; one = one.parentNode) if (one === this) return true;
    return false;
  }
  take(all, k) {
    // at this place among the others
    for (const one of all) {
      if (one instanceof Element) {
        one.remove();
        one.parentNode = this;
      }
    }
    this.childNodes.splice(k, 0, ...all.map((one) => (one instanceof Element ? one : String(one))));
  }
  append(...all) {
    this.take(all, this.childNodes.length);
  }
  prepend(...all) {
    this.take(all, 0);
  }
  before(...all) {
    this.parentNode.take(all, this.parentNode.childNodes.indexOf(this));
  }
  remove() {
    if (this.parentNode) {
      this.parentNode.childNodes.splice(this.parentNode.childNodes.indexOf(this), 1);
    }
    this.parentNode = null;
  }
  replaceChildren(...all) {
    for (const one of this.children) one.parentNode = null;
    this.childNodes = [];
    this.append(...all);
  }
  cloneNode() {
    const copy = new Element(this.page, this.tagName);
    for (const [name, value] of this.own) copy.own.set(name, value);
    copy.append(...this.childNodes.map((one) => (one instanceof Element ? one.cloneNode() : one)));
    return copy;
  }
  matches(selector) {
    return isOneOf(this, selector);
  }
  closest(selector) {
    for (let one = this; one; one = one.parentNode) if (isOneOf(one, selector)) return one;
    return null;
  }
  querySelectorAll(selector) {
    return this.children.flatMap((one) => [
      ...(isOneOf(one, selector) ? [one] : []),
      ...one.querySelectorAll(selector),
    ]);
  }
  querySelector(selector) {
    return this.querySelectorAll(selector)[0] || null;
  }

  // Where it is in the window. What a test has not given a place has none
  get room() {
    return this.closest("[hidden]") ? [0, 0, 0, 0] : this.page.roomOf(this);
  }
  getBoundingClientRect() {
    const [left, top, width, height] = this.room;
    return { left, top, width, height, right: left + width, bottom: top + height, x: left, y: top };
  }
  get clientWidth() {
    return this.room[2];
  }
  get clientHeight() {
    return this.room[3];
  }
  get offsetHeight() {
    return this.room[3];
  }
  get offsetTop() {
    return this.room[1];
  }
  get scrollWidth() {
    return this.page.scrollOf(this)[0];
  }
  get scrollHeight() {
    return this.page.scrollOf(this)[1];
  }
  getBBox() {
    return this.page.see("Symbols.boxOf(at.drawing, Schematic.style.measure)");
  }
  getContext() {
    return { measureText: (text) => ({ width: 55 * text.length }) };
  }
  // (what glides is there at once)
  animate() {
    return { cancel() {}, finished: Promise.resolve() };
  }
  getAnimations() {
    return [];
  }
  scrollIntoView() {}
  select() {}

  focus() {
    const { document } = this.page;
    if (this.page.active === this) return;
    this.page.active = this;
    if (document.activeElement === this) this.fire("focusin");
  }
  addEventListener(type, act, how) {
    this.acts.push({
      type,
      act,
      isFirst: how === true || (how && how.capture) === true,
      isOnce: Boolean(how && how.once),
    });
  }
  removeEventListener(type, act) {
    this.acts = this.acts.filter((one) => one.type !== type || one.act !== act);
  }
  call(event, isFirst) {
    for (const one of [...this.acts]) {
      if (one.type === event.type && one.isFirst === isFirst) {
        if (one.isOnce) this.removeEventListener(one.type, one.act);
        one.act(event);
      }
    }
    if (!isFirst && this[`on${event.type}`]) this[`on${event.type}`](event);
  }
  // Something happens at this node: the window hears of it first and last, and in between all that
  // the node is in
  fire(type, more = {}) {
    const event = {
      type,
      target: this,
      timeStamp: this.page.now,
      button: 0,
      buttons: 0,
      clientX: 0,
      clientY: 0,
      deltaX: 0,
      deltaY: 0,
      ctrlKey: false,
      shiftKey: false,
      altKey: false,
      metaKey: false,
      repeat: false,
      isPrevented: false,
      preventDefault() {
        this.isPrevented = true;
      },
      stopPropagation() {
        this.isStopped = true;
      },
      ...more,
    };
    this.page.window.call(event, true);
    for (
      let one = this === this.page.window ? null : this;
      one && !event.isStopped;
      one = one.parentNode
    ) {
      event.currentTarget = one;
      one.call(event, false);
    }
    if (!event.isStopped) this.page.window.call(event, false);
    return event;
  }
  click(more) {
    return this.fire("click", more);
  }
}

// -------------------------------------------------------------------- the page

class Page {
  // `ask`: the engine, as of asker.js. `isStill`: the person wants no motion
  constructor(ask, { width = 1200, height = 800, isStill = true } = {}) {
    Object.assign(this, {
      ask,
      now: 1000,
      sent: [],
      ids: new Map(),
      open: new Set(),
      held: [],
      isHeld: () => false,
      pictures: [],
      observers: [],
      width,
      height,
      inside: {},
      active: undefined,
    });
    const page = this;
    const body = new Element(this, "body");
    const head = new Element(this, "head");
    const window = (this.window = new Element(this, "window"));
    const document = (this.document = {
      body,
      head,
      hidden: false,
      createElement: (tag) => new Element(page, tag),
      createElementNS: (_, tag) => new Element(page, tag),
      getElementById: (id) => page.$(id),
      querySelector: (selector) => body.querySelector(selector),
      hasFocus: () => true,
      get activeElement() {
        return page.active && page.active.isConnected ? page.active : body;
      },
    });
    this.fill(HTML.slice(HTML.indexOf("<body"), HTML.indexOf("<script src")));
    if (isStill) body.classList.add("vscode-reduce-motion");
    Object.defineProperties(window, {
      innerWidth: { get: () => page.width },
      innerHeight: { get: () => page.height },
    });
    class ResizeObserver {
      constructor(act) {
        page.observers.push((this.one = { act, sizes: new Map() }));
      }
      observe(node) {
        this.one.sizes.set(node, undefined);
      }
    }
    this.world = vm.createContext({
      document,
      window,
      ResizeObserver,
      console,
      setTimeout,
      clearTimeout,
      queueMicrotask,
      structuredClone,
      devicePixelRatio: 1,
      performance: { now: () => page.now },
      matchMedia: () => ({ matches: false }),
      getComputedStyle: () => ({ fontFamily: "sans-serif" }),
      getSelection: () => "",
      navigator: {},
      requestAnimationFrame: (act) => page.pictures.push(act),
      api: { postMessage: (message) => page.take(structuredClone(message)), setState() {} },
    });
    // (the drawings are made here, and not in threads)
    const layout = async (level, _, like) => {
      const { sheet, ...drawing } =
        (await this.see("Schematic").layout(
          structuredClone(level),
          elk,
          Boolean(level.volts),
          like,
        )) || {};
      return drawing.parts && drawing;
    };
    for (const [, name] of HTML.matchAll(/<script src="\{\{media\}\}\/([\w.]+)">/g)) {
      if (name === "drawings.js") {
        Object.assign(this.world, { Drawings: { of: layout, start() {}, ahead() {} } });
      } else vm.runInContext(read(name), this.world, { filename: path.join(media, name) });
    }
    this.settle();
  }
  // The nodes of page.html, each in the one that it is in
  fill(html) {
    const { document } = this;
    const open = [document.body];
    for (const [, end, tag, given] of html.matchAll(
      /<(\/?)(\w+)((?:\s+[\w-]+(?:="[^"]*"|='[^']*')?)*)\s*>/g,
    )) {
      if (end) {
        open.pop();
        continue;
      }
      const node = tag === "body" ? document.body : document.createElement(tag);
      for (const [, name, a, b] of given.matchAll(/([\w-]+)(?:="([^"]*)"|='([^']*)')?/g)) {
        node.setAttribute(name, a ?? b ?? "");
      }
      if (tag !== "body") {
        open.at(-1).append(node);
        open.push(node);
      }
    }
  }
  // What the page has under this name, or what comes out of this expression there
  see(code) {
    return vm.runInContext(`(${code})`, this.world);
  }

  // ----- the window

  // What is where: the buttons above, the panel on the right if it is open, and the table below
  roomOf(node) {
    const { width, height } = this;
    const isThere = (id) => Boolean(this.$(id) && !this.$(id).hidden);
    const side = isThere("side") ? 300 : 0;
    const low = height - 80 - (isThere("table") ? 260 : 0);
    const { id } = node;
    if (id === "bar") return [0, 0, width, 40];
    if (id === "sheet" || id === "view") return [0, 60, width - side, low];
    if (id === "side") return [width - side, 60, side, low];
    if (node.classList.contains("body") && node.closest("#side")) {
      return [width - side, 90, side, low - 30];
    }
    if (node.classList.contains("table-body")) return [0, height - 220, width, 200];
    return [0, 0, 0, 0];
  }
  // How much there is in it, [width, height]: as much as it has room for, if a test does not say
  // otherwise with `inside`, by its id or its class
  scrollOf(node) {
    const more = this.inside[node.id || node.className];
    return more ? more(node) : node.room.slice(2);
  }
  resize(width, height = this.height) {
    Object.assign(this, { width, height });
    this.settle();
    this.window.fire("resize");
  }
  // Who waits for another size of a node hears of it
  settle() {
    for (let isNew = true; isNew;) {
      isNew = false;
      for (const { act, sizes } of this.observers) {
        const all = [...sizes].filter(([node, was]) => node.room.slice(2).join(" ") !== was);
        for (const [node] of all) sizes.set(node, node.room.slice(2).join(" "));
        if (!all.length) continue;
        isNew = true;
        act();
      }
    }
  }
  // The next pictures, each `ms` after the one before
  picture(count = 1, ms = 16) {
    for (let k = 0; k < count; k++) {
      const all = this.pictures;
      this.now += ms;
      this.pictures = [];
      for (const act of all) act(this.now);
      this.settle();
    }
  }
  // Until all is answered and nothing moves any more, and `is()`
  async rest(is = () => true) {
    for (const end = Date.now() + 20000; ;) {
      for (let k = 0; k < 4; k++) await new Promise((done) => setImmediate(done));
      const isIdle =
        !this.pictures.length &&
        [...this.open].every(({ question }) => question && this.isHeld(question));
      this.picture();
      if (isIdle && is()) return;
      if (Date.now() > end) throw new Error(`it does not come: ${is}`);
    }
  }

  // ----- the plugin

  // What the page asks for it gets, but the answer to a question of which `isHeld` says so only
  // after `free()`
  take(message) {
    this.sent.push(message);
    const { type, path, question = ["children", path], id } = message;
    if (type !== "ask" && type !== "go") return;
    const say = (answer) => {
      this.open.delete(message);
      if (type === "go") this.show(answer);
      else this.send({ type: "answer", id, answer });
    };
    this.open.add(message);
    this.ask(...question).then((answer) =>
      this.isHeld(question) ? this.held.push(() => say(answer)) : say(answer),
    );
  }
  free() {
    this.isHeld = () => false;
    for (const say of this.held.splice(0)) say();
  }
  send(data) {
    this.window.fire("message", { data: structuredClone(data) });
  }
  show(level, more) {
    this.send({
      type: "level",
      deck: "test.sp",
      file: "/test.sp",
      version: 1,
      extra: [],
      level,
      ...more,
    });
  }
  async go(at) {
    const level = await this.ask("children", at);
    if (level.error) throw new Error(level.error);
    delete this.document.body.dataset.drawn;
    this.show(level);
    await this.rest(() => this.document.body.dataset.drawn !== undefined);
  }
  // The netlist is compared with another one
  async compare(name) {
    this.send({
      type: "changes",
      changes: { ...(await this.ask("compare", this.ask.file(name))), name, place: "", version: 1 },
    });
    await this.rest();
  }

  // ----- the person

  // (the same ones are asked for again and again)
  $(id) {
    let node = this.ids.get(id);
    if (!node || node.id !== id || !node.isConnected) {
      this.ids.set(id, (node = this.document.body.querySelector(`#${id}`)));
    }
    return node;
  }
  get view() {
    return { ...this.see("canvas.state().view") };
  }
  get selection() {
    return JSON.parse(JSON.stringify(this.see("at.selection") ?? null));
  }
  // A key goes down where the keyboard is, or at `node`, and up again
  down(key, more, node = this.document.activeElement) {
    return node.fire("keydown", { key, ...more });
  }
  up(key, more) {
    return this.document.activeElement.fire("keyup", { key, ...more });
  }
  key(key, more, node) {
    const event = this.down(key, more, node);
    this.up(key);
    return event;
  }
  // The mouse at a point of the sheet. What is drawn there nobody knows here: it is on `node`
  mouse(type, [x, y], more = {}, node = this.$("sheet")) {
    const [left, top] = this.$("sheet").room;
    return node.fire(type, { clientX: left + x, clientY: top + y, ...more });
  }
  // It is pressed at the first one of these points, goes to the others, and is let go at the last
  // one
  drag(points, more = {}, node) {
    const buttons = more.button === 2 ? 2 : 1;
    const last = points.at(-1);
    this.mouse("mousedown", points[0], { ...more, buttons }, node);
    for (const at of points.slice(1)) this.mouse("mousemove", at, { ...more, buttons }, node);
    this.mouse("mouseup", last, more, node);
    if (buttons === 1) this.mouse("click", last, more, node);
  }
  click(at, more, node) {
    this.drag([at], more, node);
  }
  // Where a point of the drawing is on the sheet
  spot([x, y]) {
    const { view } = this;
    return [x * view.k + view.x, y * view.k + view.y];
  }
}

// The page with this netlist, and with `others`, `{ name: text }`. Its top level is open
async function pageOf(t, netlist, { others, ...how } = {}) {
  const page = new Page(await asker(t, { "test.sp": netlist, ...others }), how);
  await page.go("");
  return page;
}

module.exports = { pageOf };
