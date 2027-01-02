// The schematics of a block and of all that is in it, as one page of HTML that needs nothing else:
// to print, to save as PDF in a browser, or to send to somebody who does not have this program.
// Each cell is there once, with the sizes of its devices; a click on a block goes to its schematic.
// Threads of their own do the drawing, so the view goes on meanwhile.
const os = require("os");
const { Worker, isMainThread, parentPort, workerData } = require("worker_threads");
const { sheetOf, toolsOf, safe } = require("./picture");

const MOST = 500; // cells of one document
// elements of a level: nobody can read more on paper, and the file would be too large for a browser
const LARGE = 500;
const PENS = 4; // threads that draw
const WIDE = 1300;
const HIGH = 760; // px of a drawing: a larger one gets a larger sheet of paper

const STYLE = `
@page { size: A4 landscape; margin: 11mm; }
@page large { size: A3 landscape; margin: 11mm; }
body { font: 14px/1.45 system-ui, sans-serif; color: #111; background: #fff; margin: 0 auto; max-width: 1700px; padding: 26px 30px 80px; }
h1 { font-size: 26px; font-weight: 600; margin: 0; }
h2 { font-size: 19px; font-weight: 600; margin: 0; display: flex; align-items: baseline; gap: 6px 14px; flex-wrap: wrap; }
h3 { font-size: 13px; margin: 12px 0 4px; }
p { margin: 3px 0; }
small, .faint { font-size: 13px; font-weight: 400; color: #555; }
a { color: #1552a8; text-decoration: none; }
a:hover { text-decoration: underline; }
nav { columns: 250px; column-gap: 34px; margin-top: 18px; padding: 12px 0; border-top: 1px solid #ccc; }
nav a { display: flex; gap: 10px; justify-content: space-between; break-inside: avoid; padding: 1px 0; }
nav small { white-space: nowrap; }
section { border-top: 1px solid #ccc; padding: 18px 0 26px; }
.sheet { display: flex; flex-wrap: wrap; align-items: flex-start; gap: 0 40px; }
.sheet > div { max-width: 100%; }
.figure { overflow: auto; }
svg { display: block; max-width: 100%; height: auto; margin: 14px 0 6px; }
svg a:hover .box { stroke-width: 2.6px; }
input:checked ~ .sheet svg { max-width: none; }
label { color: #1552a8; font-size: 13px; cursor: pointer; }
table { border-collapse: collapse; font-size: 12px; font-variant-numeric: tabular-nums; }
th, td { text-align: left; padding: 2px 16px 2px 0; border-bottom: 1px solid #e4e4e4; vertical-align: top; }
th { font-weight: 600; }
.right { text-align: right; }
.up { margin-left: auto; font-size: 13px; font-weight: 400; }
.sign { display: inline-block; width: 15px; text-align: center; border-radius: 3px; font-weight: 700; margin-right: 6px; }
.sign.changed { background: #f0b400; }
.sign.new { background: #2ea043; color: #fff; }
.sign.gone { background: #e5484d; color: #fff; }
s { color: #777; }
@media print {
  body { max-width: none; padding: 0; font-size: 12px; -webkit-print-color-adjust: exact; print-color-adjust: exact; }
  .up, label { display: none; }
  section, tr { break-inside: avoid; }
  section:first-of-type { break-inside: auto; } /* it begins below the list */
  h2, h3 { break-after: avoid; }
  .figure { overflow: visible; break-inside: avoid; }
  input:checked ~ .sheet svg, svg { max-width: 100%; max-height: 160mm; }
  .large { page: large; }
  .large svg { max-height: 245mm; }
  thead { display: table-header-group; }
}`;

const SIGNS = { changed: "~", new: "+", gone: "−" };
const join = (above, name) => (above ? `${above}.${name}` : name);
// (not one whose cell is missing, or a device of the process)
const isBlock = (e) => e.kind === "instance" && e.cell && !e.device;

// The levels of the document, a cell before those that are in it: `[{ path, depth, definition,
// cell, copies, mosfets }]`
async function levelsOf(ask, start) {
  const all = [];
  const seen = new Set(); // cells, by their number
  async function visit(path, depth) {
    const level = await ask("children", path);
    const isList = level.definitions; // (a netlist without a top level: its top cells)
    seen.add(level.definition);
    if (!isList && (level.count || level.cell)) {
      all.push({
        path: level.path,
        depth,
        definition: level.definition,
        cell: level.cell,
        copies: level.copies,
        mosfets: level.mosfets,
      });
    }
    for (const e of level.elements) {
      if (isBlock(e) && !seen.has(e.definition)) {
        await visit(join(level.path, e.name), depth + (isList ? 0 : 1));
      }
    }
  }
  await visit(start, 0);
  return all;
}

const heading = (title, table) => (table ? `<h3>${safe(title)}</h3>${table}` : "");
const tableOf = (titles, rows) =>
  rows.length
    ? `<table><thead><tr>${titles.map((title) => `<th>${title}</th>`).join("")}</tr></thead><tbody>${rows.map((row) => `<tr>${row.map((cell) => `<td>${cell}</td>`).join("")}</tr>`).join("")}</tbody></table>`
    : "";

// What a test bench does
function simulationOf({ temperatures, analyses, measures, params, libraries }) {
  const { Words } = toolsOf();
  const rows = [
    ...(temperatures.length
      ? [["Temperature", temperatures.map((t) => `${t} °C`).join(", ")]]
      : []),
    ...libraries.map((one) => ["Library", Words.corner(one)]),
    ...analyses.map(({ text }) => Words.analysis(text)),
    ...measures.map(({ text }) => {
      const [name, what] = Words.measure(text);
      return [`Measure ${name}`, what];
    }),
    ...params.map(({ name, text }) => [`Parameter ${name}`, text]),
  ];
  return heading(
    "What is simulated",
    rows.length &&
      `<table>${rows.map(([name, value]) => `<tr><td>${safe(name)}</td><td>${safe(value)}</td></tr>`).join("")}</table>`,
  );
}

// The devices of a level with their sizes, and its blocks with what they are connected to; of a
// level that is too large to be drawn, only how many blocks it has of each cell. `to(element)`: the
// link to the cell of a block
function partsOf(level, to) {
  const { Devices, Schematic, Words } = toolsOf();
  const isLarge = level.count > LARGE;
  const isDevice = (e) => Schematic.kindOf(e) !== "block";
  const rows = Devices.sorted(
    level.elements
      .filter(isDevice)
      .map((e) => Devices.rowOf(e, { path: level.path, cell: level.cell, copies: level.copies })),
    { key: "name" },
  );
  const columns = Devices.COLUMNS.filter(
    ([key]) => key !== "cell" && rows.some((row) => Devices.textOf(row, key) !== ""),
  );
  const cells = (tag, textOf) =>
    `<tr>${columns.map((column) => `<${tag}${column[3] ? ' class="right"' : ""}>${safe(textOf(column))}</${tag}>`).join("")}</tr>`;
  const devices =
    rows.length &&
    `<table><thead>${cells("th", ([, title]) => title)}</thead><tbody>${rows
      .slice(0, LARGE)
      .map((row) => cells("td", ([key]) => Devices.textOf(row, key)))
      .join("")}</tbody></table>`;
  const blocks = level.elements.filter((e) => !isDevice(e));
  const link = (e) => (to(e) ? `<a href="#${to(e)}">${safe(e.cell)}</a>` : safe(e.cell || ""));
  const counts = new Map();
  for (const e of isLarge ? blocks : []) counts.set(link(e), (counts.get(link(e)) || 0) + 1);
  const matches = (level.matches || []).map(Words.match);
  return (
    heading(
      "Current mirrors and pairs",
      matches.length > 0 &&
        tableOf(
          ["Transistors", "", "Widths"],
          matches.map(({ title, names, ratio }) => [safe(names), title, safe(ratio)]),
        ),
    ) +
    heading(
      `Devices${rows.length > LARGE ? `: the first ${Words.whole(LARGE)} of ${Words.whole(rows.length)}` : ""}`,
      devices,
    ) +
    heading(
      `Blocks${level.blocks > blocks.length ? `: the first ${Words.whole(blocks.length)} of ${Words.whole(level.blocks)}` : ""}`,
      isLarge
        ? tableOf(
            ["Cell", "Blocks"],
            [...counts].sort((a, b) => b[1] - a[1]).map(([cell, n]) => [cell, Words.whole(n)]),
          )
        : tableOf(
            ["Name", "Cell", "Pins"],
            blocks.map((e) => [
              safe(e.name),
              link(e),
              e.pins.map(([pin, net]) => `${safe(pin)}=<b>${safe(net)}</b>`).join(" "),
            ]),
          ),
    )
  );
}

// What is different in a level from the version that the netlist is compared with. The parameters
// and the commands of the simulation belong to the top level
const isMark = (one) =>
  one.is !== "renamed" && !(one.layout && !one.of && !one.values && !one.pins);
function differencesOf(changes, change, isTop) {
  if (!changes) return "";
  const { Words } = toolsOf();
  const { ports = {}, defaults = [], rows = [] } = change || {};
  const fromTo = ([words, was, now]) =>
    `${safe(words)} ${was && now ? `<s>${safe(was)}</s> → <b>${safe(now)}</b>` : now ? `<b>${safe(now)}</b> is new` : `<s>${safe(was)}</s> is gone`}`;
  const own = [
    ...defaults,
    ...(ports.new || []).map((pin) => ["Pin", "", pin]),
    ...(ports.gone || []).map((pin) => ["Pin", pin, ""]),
    ...(ports.renamed || []).map(([, was, now]) => ["Pin", was, now]),
  ].map(fromTo);
  if (ports.order) own.push("The pins are in another order");
  const line = (is, title, text) =>
    `<tr><td><span class="sign ${is}">${SIGNS[is]}</span><b>${safe(title)}</b></td><td>${text}</td></tr>`;
  const isOf = (was, now) => (was && now ? "changed" : now ? "new" : "gone");
  const all = [
    ...(own.length ? [line("changed", "The cell itself", own.join("<br>"))] : []),
    ...rows
      .filter(isMark)
      .map((one) =>
        line(
          one.is,
          one.element,
          one.is === "changed"
            ? Words.changes(one).map(fromTo).join("<br>")
            : `${one.is === "new" ? "new" : "gone"}: ${safe(one.about || Words.kind(one.kind))}`,
        ),
      ),
    ...(isTop
      ? [
          ...changes.params.map((one) =>
            line(isOf(one[1], one[2]), `Parameter ${one[0]}`, fromTo(["", one[1], one[2]])),
          ),
          ...changes.lines.map(([was, now]) =>
            line(isOf(was, now), "Simulation", fromTo(["", was, now])),
          ),
        ]
      : []),
  ];
  return heading(
    `Different from ${changes.name}${change && change.was ? `, where the cell is ${change.was}` : ""}`,
    all.length && `<table>${all.join("")}</table>`,
  );
}

const countOf = (n, copies, Words) =>
  [n ? `${Words.short(n)} MOS` : "", copies > 1 ? `×${Words.short(copies)}` : ""]
    .filter(Boolean)
    .join(" ");

// `path`: the level to start with; `netlist`: `{ name, time }`; `changes`: what is different from
// another version; `point`: the operating point that is shown, `{ words, beside }`; `copyOf(level,
// rows)`: how the designer has drawn it (drawn.js), if that is wanted and known. `pens`: each draws
// one level at a time
async function make(ask, { path, netlist, changes, point, copyOf }, tell, pens) {
  const { Words, Symbols, Copied } = toolsOf();
  const found = await levelsOf(ask, path);
  const levels = found.slice(0, MOST);
  const places = new Map(levels.map((one, k) => [one.definition, `c${k + 1}`]));
  const parts = [];
  const marks = [];
  let next = 0;
  let count = 0;
  let copies = 0;
  const titleOf = (one) => one.cell || "Top level";
  const isNewHere = (one) => changes && changes.new.some((c) => c.definition === one.definition);
  async function write(k, draw) {
    const one = levels[k];
    const level = await ask("children", one.path);
    const isTop = !one.path && !one.cell;
    const change = changes && changes.cells.find((c) => c.definition === one.definition);
    const isNew = isNewHere(one);
    const size = level.count;
    const to = (e) => isBlock(e) && places.get(e.definition);
    const links = new Map(level.elements.filter(to).map((e) => [e.name, `#${to(e)}`]));
    const halos = (change ? change.rows : [])
      .filter((r) => isMark(r) && r.is !== "gone")
      .map((r) => ({ part: r.element, is: r.is }));
    const differences = differencesOf(changes, change, isTop);
    const lists = [
      differences,
      isTop ? simulationOf(await ask("simulation")) : "",
      partsOf(level, to),
    ].join("");
    const copy =
      copyOf && size <= LARGE && Copied.isFor(change)
        ? await copyOf(level, Copied.rowsOf(change))
        : undefined;
    const own = { level, links, halos, beside: point && point.beside };
    const there = copy && (await draw({ ...own, copy }));
    const sheet = size > LARGE ? undefined : there || (await draw(own));
    if (there) copies++;
    const doubts = there ? Copied.doubtsOf(copy, change).map(([title]) => title) : [];
    const example =
      one.copies > 1
        ? level.volts
          ? `the values are those of ${one.path}`
          : level.defaults || level.passed
            ? `the sizes are those of ${one.path}`
            : `for example as ${one.path}`
        : one.copies
          ? `as ${one.path}`
          : "";
    const said = [
      one.mosfets && Words.some(one.mosfets, "transistor"),
      one.cell &&
        one.path !== one.cell &&
        [Words.used(one.copies), example].filter(Boolean).join(", "),
      isNew && `not in ${changes.name}`,
      there && `as ${copy.lib}/${copy.cell} in Virtuoso`,
    ]
      .filter(Boolean)
      .join(" · ");
    const isWide = sheet && sheet.width > WIDE;
    const isLarge = isWide || (sheet && sheet.height > HIGH);
    const none =
      size > LARGE
        ? `${Words.whole(size)} elements: too many for one drawing.`
        : size
          ? "It could not be drawn."
          : "There is nothing in it.";
    marks[k] = isNew ? "new" : change || differences ? "changed" : "";
    parts[k] =
      `<section id="c${k + 1}"${isLarge ? ' class="large"' : ""}>${isWide ? `<input type="checkbox" id="z${k + 1}" hidden>` : ""}<h2>${safe(titleOf(one))}<small>${safe(said)}</small>${isWide ? `<label for="z${k + 1}">Larger / smaller</label>` : ""}<a class="up" href="#list">All schematics</a></h2>${doubts.length ? `<p class="faint">The schematic and the netlist are not the same: ${safe(doubts.join(" · "))}</p>` : ""}
<div class="sheet"><div class="figure">${sheet ? sheet.svg : `<p class="faint">${none}</p>`}</div>${lists ? `<div>${lists}</div>` : ""}</div></section>`;
    tell(++count, levels.length);
  }
  await Promise.all(
    pens.map(async (draw) => {
      while (next < levels.length) await write(next++, draw);
    }),
  );
  const title = path && levels.length ? titleOf(levels[0]) : netlist.name;
  const total = levels.reduce((most, one) => Math.max(most, one.mosfets), 0);
  const about = [
    `Netlist ${netlist.name} of ${netlist.time.toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric" })}, ${netlist.time.toLocaleTimeString("en-GB", { hour: "2-digit", minute: "2-digit" })}`,
    Words.some(levels.length, "schematic"),
    total && Words.some(total, "transistor"),
    changes && `compared with ${changes.name}: what is different is marked`,
    point && `with the operating point of ${point.words}`,
  ]
    .filter(Boolean)
    .join(" · ");
  const basis = !copies
    ? "Drawn from the netlist: the places of the devices are not those of the original schematic."
    : `${copies < parts.length ? `${Words.whole(copies)} of these are` : "Each one is"} drawn as in Virtuoso, with the connections and the values of the netlist.${copies < parts.length ? " The program has chosen the places of the devices in the others." : ""}`;
  const row = (one, k) =>
    `<a href="#c${k + 1}"><span style="padding-left: ${Math.min(8, one.depth) * 14}px">${marks[k] ? `<span class="sign ${marks[k]}">${SIGNS[marks[k]]}</span>` : ""}${safe(titleOf(one))}</span><small>${countOf(one.mosfets, one.copies, Words)}</small></a>`;
  const text = `<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>${safe(title)}: schematics</title><style>${STYLE}
svg { ${Symbols.print} font-family: system-ui, sans-serif; } ${Symbols.css}${copies ? Copied.css : ""}</style></head><body>
<h1>${safe(title)}</h1><p>${safe(about)}</p><p class="faint">${basis}${found.length > levels.length ? ` These are the first ${Words.whole(levels.length)} of ${Words.whole(found.length)} cells.` : ""}</p>
<nav id="list">${levels.map(row).join("\n")}</nav>
${parts.join("\n")}
</body></html>
`;
  return { text, count: levels.length };
}

// `engine(...question)`: its answer. `tell(done, all)` hears how far it is. `stop`: a function that
// gets what ends it. `{ text, count }`, or undefined when it was ended
async function documentOf(engine, what, tell, stop) {
  const ask = async (...question) => {
    const answer = await engine(...question);
    if (answer.error) throw new Error(answer.error);
    return answer;
  };
  const threads = Array.from(
    { length: Math.min(PENS, os.cpus().length) },
    () => new Worker(__filename, { workerData: "pen" }),
  );
  const over = new Promise((_, failed) => {
    for (const thread of threads) thread.on("error", failed);
  });
  const ended = new Promise((done) => stop(() => done(undefined)));
  const pens = threads.map(
    (thread) => (work) =>
      new Promise((done) => {
        thread.once("message", done);
        thread.postMessage(work);
      }),
  );
  try {
    return await Promise.race([make(ask, what, tell, pens), over, ended]);
  } finally {
    for (const thread of threads) thread.terminate();
  }
}

if (!isMainThread && workerData === "pen") {
  parentPort.on("message", async ({ level, links, halos, beside, copy }) =>
    parentPort.postMessage(
      await sheetOf(level, (name) => links.get(name), halos, beside, copy).catch(() => undefined),
    ),
  );
}

module.exports = { documentOf };
