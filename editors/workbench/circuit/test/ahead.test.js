// The list of what goes into the schematics (../media/ahead.js), without a browser: what is ticked
// is what the plugin is asked for
const assert = require("node:assert/strict");
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const { it } = require("./asker");

// The list in a page whose nodes are { tag, props, inside }. `sent`: what it has asked for
function page() {
  const h = (tag, props, ...inside) => ({
    tag,
    props: props || {},
    inside: inside.flat(9).filter(Boolean),
  });
  const sent = [];
  const code = ["words", "changes", "ahead"]
    .map((name) => fs.readFileSync(path.join(__dirname, `../media/${name}.js`), "utf8"))
    .join("\n");
  const world = vm.createContext({
    h,
    icon: (name) => h("icon", { name }),
    fromTo: (...all) => h("span", {}, all.join(" ")),
    signOf: () => h("span"),
    $: () => undefined,
  });
  const Ahead = vm.runInContext(`${code}\nAhead`, world);
  const parts = {
    link: (words, onclick) => h("link", { onclick }, words),
    list: (key, rows, make) => rows.map(make),
    section: (title, count, ...inside) => h("section", {}, title, inside),
  };
  const list = Ahead(parts, {
    render() {},
    go() {},
    ahead: (step, more) => sent.push(JSON.parse(JSON.stringify([step, more]))),
  });
  const find = (nodes, is) =>
    [nodes]
      .flat(9)
      .filter((one) => one && one.tag)
      .flatMap((one) => [...(is(one) ? [one] : []), ...find(one.inside, is)]);
  const textOf = (one) =>
    one && one.tag
      ? textOf(one.inside)
      : Array.isArray(one)
        ? one.map(textOf).join("\n")
        : String(one ?? "");
  return {
    sent,
    text: (ahead) => textOf(list.content(ahead)),
    line: (ahead) => list.line(ahead, () => sent.push(["open"])),
    find: (ahead, is) => find(list.content(ahead), is)[0],
    box: (ahead) => find(list.content(ahead), ({ tag }) => tag === "input")[0].props,
  };
}
const DO = { state: "do", what: "value", name: "w", was: "1u", now: "2u" };
const OTHER = {
  state: "other",
  isFree: true,
  here: "5",
  what: "value",
  name: "m",
  was: "1",
  now: "2",
};
const aheadOf = (state, ...items) => ({
  count: 1,
  unsaved: [],
  new: [],
  params: [],
  lines: [],
  globals: [],
  sheets: [
    {
      id: "a",
      name: "amp",
      lib: "lib",
      path: "x1",
      isLooked: true,
      rows: [{ element: "mm1", is: "changed", kind: "nmos", state, items }],
    },
  ],
});
const isUpdate = ({ props }) => props.id === "ahead-change";
const isWrite = ({ tag, inside }) => tag === "link" && inside.includes("Write over it");

it("a change that was left out, and that somebody has made otherwise since then, can be written over", () => {
  const { sent, find, box } = page();
  const before = aheadOf("do", DO);
  const after = aheadOf("other", OTHER);
  box(before).onchange({ target: { checked: false } });
  assert.equal(find(before, isUpdate), undefined);
  box(after).onchange({ target: { checked: true } });
  find(after, isUpdate).props.onclick();
  assert.deepEqual(sent, [["change", { skip: {}, over: { a: ["mm1"] }, isKept: false }]]);
});
it("what is not ticked does not go in, also when it was to be written over", () => {
  const { sent, find, box } = page();
  const both = aheadOf("do", DO, OTHER);
  find(both, isWrite).props.onclick();
  box(both).onchange({ target: { checked: false } });
  assert.deepEqual([box(both).checked, find(both, isUpdate)], [false, undefined]);
  find(both, isWrite).props.onclick(); // (that asks for it again)
  assert.equal(box(both).checked, true);
  find(both, isUpdate).props.onclick();
  assert.deepEqual(sent, [["change", { skip: {}, over: { a: ["mm1"] }, isKept: false }]]);
});
it("what both sides leave open together is told before it goes into the new netlist: the corner leads to it", () => {
  const { sent, text, line } = page();
  const found = [
    {
      cell: "amp",
      title: "One end of rg is open",
      more: "Its net gate has no other connection.",
    },
  ];
  const missing = (more) => ({
    ...aheadOf("do"),
    count: 0,
    sheets: [],
    missing: { count: 1, words: ["amp: new rg (1 kΩ)"], left: [], ...more },
  });
  const button = (ahead) => line(ahead).find(({ tag }) => tag === "button.answer");
  assert.deepEqual(
    [missing(), missing({ found })].map((ahead) => button(ahead).inside),
    [["Bring it over"], ["Show"]],
  );
  button(missing({ found })).props.onclick();
  assert.deepEqual(sent, [["open"]]);
  assert.match(
    text(missing({ found })),
    /new rg[^]*Look at this afterwards:\namp: One end of rg is open\. Its net gate has no other connection\.\nBring it over/,
  );
  assert.doesNotMatch(text(missing()), /afterwards/);
});
