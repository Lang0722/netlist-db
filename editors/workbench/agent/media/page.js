// The page of the agent: a terminal (xterm.js) for the program that draws the conversation, and
// above it a line with what the agent sees. The words of the terminal that name something in the
// circuit are links.
"use strict";
const $ = (id) => document.getElementById(id);
const tell = (type, more) => api.postMessage({ type, ...more });

// ------------------------------------------------------------------- how it looks

const PALETTES = {
  // those of VS Code: the workbench has no terminal, and so no colours for one
  dark: [
    "#000000",
    "#cd3131",
    "#0dbc79",
    "#e5e510",
    "#2472c8",
    "#bc3fbc",
    "#11a8cd",
    "#e5e5e5",
    "#666666",
    "#f14c4c",
    "#23d18b",
    "#f5f543",
    "#3b8eea",
    "#d670d6",
    "#29b8db",
    "#ffffff",
  ],
  light: [
    "#000000",
    "#cd3131",
    "#107c10",
    "#949800",
    "#0451a5",
    "#bc05bc",
    "#0598bc",
    "#555555",
    "#666666",
    "#cd3131",
    "#14ce14",
    "#b5ba00",
    "#0451a5",
    "#bc05bc",
    "#0598bc",
    "#a5a5a5",
  ],
};
const NAMES = [
  "black",
  "red",
  "green",
  "yellow",
  "blue",
  "magenta",
  "cyan",
  "white",
  "brightBlack",
  "brightRed",
  "brightGreen",
  "brightYellow",
  "brightBlue",
  "brightMagenta",
  "brightCyan",
  "brightWhite",
];
const css = (name) => getComputedStyle(document.body).getPropertyValue(`--vscode-${name}`).trim();
function theme() {
  const isLight = /vscode-(high-contrast-)?light/.test(document.body.className);
  const palette = PALETTES[isLight ? "light" : "dark"];
  const foreground =
    css("terminal-foreground") || css("editor-foreground") || (isLight ? "#3b3b3b" : "#cccccc");
  return {
    background: getComputedStyle(document.body).backgroundColor,
    foreground,
    cursor: css("terminalCursor-foreground") || foreground,
    selectionBackground:
      css("terminal-selectionBackground") || css("editor-selectionBackground") || "#264f78",
    ...Object.fromEntries(
      NAMES.map((name, k) => [
        name,
        css(`terminal-ansi${name[0].toUpperCase()}${name.slice(1)}`) || palette[k],
      ]),
    ),
  };
}

// The font is the one of the text in the editor. In the Circuit Workbench that is JetBrains Mono,
// unless another one is set. Without a setting, VS Code takes what `monospace` is on the machine:
// in the usual one an underscore is hardly to be seen, and the names of nets are full of them. So
// it is JetBrains Mono there as well, and in place of a font that the machine does not have. A page
// sees no font of the editor: it has its own copy.
const FONT = '"JetBrains Mono"';
// it is loaded: the terminal measures the letters when it gets the name of a font, and not again
let hasFont = false;
function font() {
  const given = css("editor-font-family");
  const others = given.replace(/^(["']?)JetBrains Mono\1(,\s*|$)/, "");
  const isOther = given && others === given && !/^(monospace|'Droid Sans Mono')/.test(given);
  const fontFamily = [isOther && given, hasFont && FONT, !isOther && others, "monospace"]
    .filter(Boolean)
    .join(", ");
  const fontSize = parseFloat(css("editor-font-size")) || 13;
  return {
    fontFamily,
    fontSize,
    fontWeight: "normal",
    lineHeight: rowOf(`${fontSize}px ${fontFamily}`),
  };
}
// The height of a row, as a multiple of what the font asks for: with some sizes of some fonts the
// lowest pixels of `_` do not fit in, and the terminal cuts them off
function rowOf(name) {
  const g = document.createElement("canvas").getContext("2d");
  g.font = name;
  const {
    fontBoundingBoxAscent: above,
    fontBoundingBoxDescent: below,
    actualBoundingBoxDescent: lowest,
  } = g.measureText("_");
  return Math.max(1, (above + Math.ceil(lowest) + 0.01) / (above + below));
}

const term = new Terminal({
  ...font(),
  theme: theme(),
  cursorBlink: true,
  scrollback: 20000,
  minimumContrastRatio: 4.5,
  drawBoldTextInBrightColors: false,
  linkHandler: { activate: (_, url) => tell("web", { url }), allowNonHttpProtocols: false },
});
const fit = new FitAddon.FitAddon();
term.loadAddon(fit);
term.open($("screen"));
new MutationObserver(() => {
  Object.assign(term.options, { theme: theme(), ...font() });
  resize();
}).observe(document.documentElement, { attributes: true, attributeFilter: ["style"] });

let size = "";
let waits;
function resize() {
  clearTimeout(waits);
  if (!$("screen").clientWidth || !$("screen").clientHeight) return; // (it is hidden)
  fit.fit();
  const now = `${term.cols} ${term.rows}`;
  if (now !== size && term.cols > 2) tell("size", { size: [term.cols, term.rows] });
  size = now;
}
new ResizeObserver(() => {
  clearTimeout(waits);
  waits = setTimeout(resize, 40);
}).observe($("screen"));

// ------------------------------------------------------------------------- keys

let isOver = false;
const isForEditor = (e) =>
  (/^F\d+$/.test(e.key) && e.key !== "F3") ||
  (e.ctrlKey &&
    ((e.shiftKey && /^[A-Z]$/i.test(e.key)) ||
      ["Tab", "PageUp", "PageDown", "F4"].includes(e.key) ||
      /^(Digit\d|Backquote)$/.test(e.code))) ||
  (e.metaKey && !/^[cv]$/i.test(e.key));
term.attachCustomKeyEventHandler((e) => {
  const key = e.key.toLowerCase();
  const isMain = (e.ctrlKey || e.metaKey) && !e.altKey;
  const own = () => {
    e.preventDefault();
    e.stopPropagation();
    return false;
  };
  if (isMain && key === "c" && (e.shiftKey || term.hasSelection())) {
    // (without a selection it stops the agent)
    if (e.type === "keydown" && term.hasSelection()) {
      tell("copy", { text: term.getSelection() });
      term.clearSelection();
    }
    return own();
  }
  if (isMain && key === "v") {
    if (e.type === "keydown") tell("paste");
    return own();
  }
  if (e.key === "Enter" && isOver) {
    if (e.type === "keydown") tell("again");
    return own();
  }
  if (e.key === "Enter" && e.shiftKey) {
    // a new line: a terminal has no code for this key
    if (e.type === "keydown") tell("input", { text: "\n" });
    return own();
  }
  return !isForEditor(e); // (what this returns false for goes on to the editor)
});
term.onData((text) => !isOver && tell("input", { text }));
term.onBinary((text) => !isOver && tell("input", { text }));
window.addEventListener("focus", () => {
  tell("keys", { has: true });
  term.focus();
});
window.addEventListener("blur", () => tell("keys", { has: false }));
term.parser.registerOscHandler(52, (data) => {
  // the program copies something
  const text = data.slice(data.indexOf(";") + 1);
  if (text !== "?") {
    tell("copy", {
      text: new TextDecoder().decode(Uint8Array.from(atob(text), (c) => c.charCodeAt(0))),
    });
  }
  return true;
});

// ------------------------------------------------------------------------ links

let asked = 0;
let take;
// the last question about names: its number, what takes the answer, and the answer until it is
// taken
let answer;
// where the terminal has looked for links the last time: the line, and its text then
let looked = {};
// What can be a name in a line of the terminal (names.js), and the columns where it is
function wordsAt(y) {
  const line = term.buffer.active.getLine(y - 1);
  if (!line) return { words: [] };
  const at = []; // the column of each letter: some are two wide
  let text = "";
  for (let x = 0; x < line.length; x++) {
    const cell = line.getCell(x);
    if (!cell || !cell.getWidth()) continue;
    const letters = cell.getChars() || " ";
    text += letters;
    for (let k = 0; k < letters.length; k++) at.push(x);
  }
  return {
    text,
    words: namesIn(text)
      .slice(0, 60)
      .map(({ word, at: k, whole, isPlace }) => ({
        word,
        whole,
        isPlace,
        from: at[k] + 1,
        to: at[k + word.length - 1] + 1,
      })),
  };
}
term.registerLinkProvider({
  provideLinks(y, done) {
    const { text, words } = wordsAt(y);
    const id = ++asked;
    looked = { y, text };
    answer = undefined;
    if (!words.length) return done(undefined);
    // `titles`: what each word leads to, or nothing
    take = (titles) =>
      done(
        words
          .map((one, k) => ({ ...one, title: titles[k] }))
          .filter(({ title, whole }) => title && !titles[whole])
          .map(({ word, whole, isPlace, from, to, title }) => ({
            text: word,
            range: { start: { x: from, y }, end: { x: to, y } },
            decorations: { underline: true, pointerCursor: true },
            activate: () => tell("open", { word, whole, isPlace, text }),
            hover() {
              $("screen").title = title;
              tell("glance", { word, text });
            }, // (the drawing shows where it is)
            leave() {
              $("screen").title = "";
              tell("glance");
            },
          })),
      );
    tell("names", { id, text, words });
  },
});
const cells = document.querySelector(".xterm-screen");
let pointer;
// The terminal hears of a move of the pointer: to the cell beside it (or to the one in the next
// line), and back
function stir(isToLine) {
  const { clientX: x, clientY: y } = pointer;
  const { left, top, width, height } = cells.getBoundingClientRect();
  const wide = width / term.cols;
  const high = height / term.rows;
  const beside = isToLine
    ? [x, y - top < high ? y + high : y - high]
    : [x - left < wide ? x + wide : x - wide, y];
  for (const [clientX, clientY] of [beside, [x, y]]) {
    cells.dispatchEvent(new MouseEvent("mousemove", { clientX, clientY }));
  }
}
// The terminal takes an answer only while the pointer is on it, and looks for a link where the
// pointer was when it asked. So the answer waits for a pointer that has left; and for one that has
// gone on in the line, the terminal hears of a move
function giveNames() {
  if (!answer || !pointer) return;
  take(answer);
  answer = undefined;
  if (!pointer.buttons && !$("screen").title) stir(); // (with a title it is on a link)
}
cells.addEventListener("mousemove", (e) => {
  if (!e.isTrusted) return;
  pointer = e;
  // The terminal keeps what it has found in a line until the pointer goes to another one, also when
  // the line has a new text by then
  if (looked.y && !e.buttons && wordsAt(looked.y).text !== looked.text) stir(true);
  giveNames();
});
cells.addEventListener("mouseleave", () => (pointer = undefined));

// ------------------------------------------------------------- what the plugin says

const button = (text, act, title = "", name = "") =>
  Object.assign(document.createElement("button"), {
    textContent: text,
    title,
    className: name,
    onclick: () => {
      tell("act", { act });
      term.focus();
    },
  });
const TAKE = {
  out: ({ text }) => term.write(text),
  clear() {
    // another conversation begins
    term.reset();
    isOver = false;
    $("over").hidden = true;
  },
  over({ text, acts }) {
    isOver = true;
    $("over").replaceChildren(text, " ", ...acts.map((one) => button(...one)));
    $("over").hidden = false;
    term.scrollToBottom();
  },
  // `parts`: the netlist, the level, and what is selected in it
  place({ parts, title, acts }) {
    $("place").replaceChildren(
      ...parts.flatMap((part, k) => [
        k ? " › " : "",
        k === parts.length - 1
          ? Object.assign(document.createElement("b"), { textContent: part })
          : part,
      ]),
    );
    Object.assign($("place"), { title, disabled: !parts.length });
    $("acts").replaceChildren(...acts.map((one) => button(...one)));
  },
  notice({ text, acts = [] }) {
    $("notice").replaceChildren(text || "", " ", ...acts.map((one) => button(...one)));
    $("notice").hidden = !text;
  },
  // no text: the program looks for a picture
  paste: ({ text }) => (text ? term.paste(text) : tell("input", { text: "\x16" })),
  names({ id, titles }) {
    if (id !== asked) return; // (the pointer is in another line by now)
    answer = titles;
    giveNames();
  },
  focus: () => term.focus(),
};
window.addEventListener("message", ({ data }) => TAKE[data.type](data));
$("place").onclick = () => tell("act", { act: "place" });

// The size is right when the font is there
Promise.all(["", "italic ", "bold "].map((style) => document.fonts.load(`${style}14px ${FONT}`)))
  .catch(() => {})
  .then(() => {
    hasFont = true;
    Object.assign(term.options, font());
    resize();
    tell("ready", { size: [term.cols, term.rows] });
  });
