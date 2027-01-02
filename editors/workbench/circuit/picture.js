// The schematic of a level as the text of an SVG, made without the page: small, for the hover in
// the text of a netlist, and as it is for a document.
const fs = require("fs");
const path = require("path");
const vm = require("vm");

// What symbols.js builds a drawing from. In the page it is a node of the document, here it only
// becomes text (without what serves the mouse)
const safe = (text) => String(text).replace(/[&<>"]/g, (c) => `&#${c.charCodeAt(0)};`);
class Shape {
  constructor(tag, attributes, inside) {
    this.tag = tag;
    this.attributes = new Map(
      Object.entries(attributes).filter(([, value]) => value !== undefined),
    );
    this.inside = inside;
  }
  setAttribute(name, value) {
    this.attributes.set(name, value);
  }
  append(...more) {
    this.inside.push(...more);
  }
  toString() {
    if (this.attributes.get("class") === "hit") return "";
    const given = [...this.attributes]
      .filter(([name]) => name !== "id" && !name.startsWith("data-"))
      .map(([name, value]) => ` ${name}="${safe(value)}"`)
      .join("");
    return `<${this.tag}${given}>${this.inside.map((one) => (one instanceof Shape ? one : safe(one))).join("")}</${this.tag}>`;
  }
}

// The code of the page, loaded when it is needed first. (There the files share their names: `needs`
// are those that one takes)
const media = path.join(__dirname, "media");
const load = (file, name, needs = {}) =>
  vm.compileFunction(
    `${fs.readFileSync(path.join(media, file), "utf8")}\nreturn ${name};`,
    Object.keys(needs),
    { filename: path.join(media, file) },
  )(...Object.values(needs));
let tools;
let elk;
function toolsOf() {
  if (tools) return tools;
  const make = (tag, attributes = {}, ...inside) => new Shape(tag, attributes, inside);
  const Schematic = require("./media/schematic.js");
  const Words = require("./media/words.js");
  const Symbols = load("symbols.js", "Symbols", { make });
  return (tools = {
    make,
    Schematic,
    Words,
    Symbols,
    Copied: load("copied.js", "Copied", { make, Schematic, Symbols, Words }),
    Devices: load("table.js", "Devices", { Schematic, Words }),
    get elk() {
      return (elk ||= new (require("./media/elk.bundled.js"))());
    },
  });
}

const COLOURS = {
  // as the page has them in the two usual themes
  dark: "--text: #cccccc; --wire: #3794ff; --device: #89d185; --supply: #d18616; --pin: #f14c4c; --box: #262626; --lit: #ffc423;",
  light:
    "--text: #3b3b3b; --wire: #1a85ff; --device: #388a34; --supply: #b46a00; --pin: #d13438; --box: #f4f4f4; --lit: #d97400;",
};
const FEW = 80; // elements that a small picture can show

// `level`: the engine's answer; it is changed. The picture is not wider and not higher than asked
// for. undefined: there is nothing to draw, or so much that nobody could read it
async function pictureOf(level, { width, height, isDark }) {
  if (level.count > FEW) return undefined;
  const { Schematic, Symbols, elk } = toolsOf();
  const drawing = await Schematic.layout(level, elk);
  if (!drawing) return undefined;
  const box = Symbols.boxOf(drawing, Schematic.style.measure);
  const k = Math.min(1, width / box.width, height / box.height);
  const [w, h] = [box.width * k, box.height * k].map(Math.ceil);
  if (k < 0.25) return undefined;
  return {
    width: w,
    height: h,
    svg: `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="${box.x} ${box.y} ${box.width} ${box.height}"><style>svg { ${isDark ? COLOURS.dark : COLOURS.light} font-family: sans-serif; } ${Symbols.css}</style>${Symbols.draw(drawing).world}</svg>`,
  };
}

// The same for a page that has the style of symbols.js. `linkOf(name)`: where a click on the part
// goes; `marks`: `{ part, is }`, what is different from another version; `beside`: which value of
// an operating point stands at the transistors; `copy`: how the designer has drawn it (drawn.js),
// if it is to be drawn so
async function sheetOf(level, linkOf, marks = [], beside, copy) {
  const tools = toolsOf();
  const { Schematic, Symbols, Copied, make } = tools;
  const hasPoint = Boolean(level.volts);
  const drawing = copy
    ? Copied.drawingOf(copy, level)
    : await Schematic.layout(structuredClone(level), tools.elk, hasPoint);
  if (!drawing || !drawing.parts.length) return undefined;
  const { world, parts } = (copy ? Copied : Symbols).draw(
    drawing,
    hasPoint ? Schematic.pointOf(level, drawing, beside) : undefined,
  );
  const box = drawing.box || Symbols.boxOf(drawing, Schematic.style.measure);
  const done = new Set();
  const halos = make("g");
  parts.inside = parts.inside.map((part) => {
    const to = linkOf(part.attributes.get("data-name"));
    return to ? make("a", { href: to }, part) : part;
  });
  for (const { part: name, is } of [
    ...marks,
    ...drawing.parts
      .filter(({ isAdded }) => isAdded)
      .map(({ name }) => ({ part: name, is: "added" })),
  ]) {
    const part = drawing.drawnAs.get(name) || name;
    const p = !done.has(part) && drawing.parts.find((one) => one.name === part);
    if (p) halos.append(Symbols.halo(p, is));
    done.add(part);
  }
  for (const one of drawing.marks || []) if (one.gone) halos.append(Symbols.halo(one, "gone"));
  world.inside.unshift(halos);
  const [width, height] = [box.width, box.height].map(Math.ceil);
  return {
    width,
    height,
    svg: `<svg width="${width}" height="${height}" viewBox="${box.x} ${box.y} ${box.width} ${box.height}">${world}</svg>`,
  };
}

module.exports = { pictureOf, sheetOf, toolsOf, load, safe, FEW };
