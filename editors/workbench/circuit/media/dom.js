// Small helpers for the elements of the page, and its icons.
const $ = (id) => document.getElementById(id);

// h("button.link", { title: "...", onclick() {} }, "text", child, ...): an HTML element
function h(tag, props = {}, ...children) {
  const [name, ...classes] = tag.split(".");
  const node = document.createElement(name);
  if (classes.length) node.className = classes.join(" ");
  for (const [key, value] of Object.entries(props)) {
    if (value === undefined || value === false) continue;
    if (key.startsWith("on") || key === "value") node[key] = value;
    else if (key === "data") Object.assign(node.dataset, value);
    else node.setAttribute(key, value === true ? "" : value);
  }
  node.append(
    ...children
      .flat(Infinity)
      .filter((c) => c !== undefined && c !== false && c !== null && c !== ""),
  );
  return node;
}

// The same for the drawing
function make(tag, attributes = {}, ...children) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (value !== undefined) node.setAttribute(name, value);
  }
  node.append(...children);
  return node;
}

const ICONS = {
  away: "M9.5 2.5h4v4M13.5 2.5 7.5 8.5M11.5 9.5v4h-9v-9h4",
  open: "M1.5 12.5V3.5h4.2l1.5 1.8h5.3v1.9M1.5 12.5l2-5.3h11l-2 5.3Z",
  back: "M9.5 3 4.5 8l5 5M4.5 8h9",
  forward: "M6.5 3l5 5-5 5M11.5 8h-9",
  up: "M3 7.5 8 2.5l5 5M8 2.5V13.5",
  find: "M7 2.2a4.8 4.8 0 1 0 0 9.6a4.8 4.8 0 1 0 0-9.6M10.6 10.6l3.6 3.6",
  plus: "M8 3v10M3 8h10",
  minus: "M3 8h10",
  fit: "M2 6V2h4M10 2h4v4M14 10v4h-4M6 14H2v-4M5.5 5.5h5v5h-5Z",
  checks: "M8 2 14.5 13.5h-13ZM8 6.2v3.6M8 11.6v.4",
  text: "M2.5 3.5h11M2.5 6.5h8M2.5 9.5h11M2.5 12.5h6",
  picture:
    "M1.5 4.5h3l1.2-1.8h4.6l1.2 1.8h3v8.5h-13ZM8 6.2a2.4 2.4 0 1 0 0 4.8a2.4 2.4 0 1 0 0-4.8",
  help: "M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M6.2 6.3a1.8 1.8 0 1 1 2.6 1.6c-.6.3-.8.6-.8 1.3M8 11.2v.4",
  panel: "M1.8 2.8h12.4v10.4H1.8ZM10 2.8v10.4",
  close: "M4 4l8 8M12 4l-8 8",
  copy: "M5.5 5.5v-3h8v8h-3M2.5 5.5h8v8h-8Z",
  copied:
    "M1.8 2.8h12.4v10.4H1.8ZM4 8h1.8M5.8 5.8v4.4M7.4 5.8v4.4M7.4 6.4H10V5M7.4 9.6H10V11M10 8h2",
  into: "M2.5 2.5h11v11h-11ZM5 8h5.5M8.2 5.5 10.7 8l-2.5 2.5",
  net: "M1.5 4.5h5v7h8M6.5 4.5h8",
  cell: "M3.5 3h9v10h-9ZM1 5.5h2.5M1 10.5h2.5M12.5 5.5H15M12.5 10.5H15",
  error: "M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M5.8 5.8l4.4 4.4M10.2 5.8l-4.4 4.4",
  warning: "M8 2 14.5 13.5h-13ZM8 6.2v3.6M8 11.6v.4",
  note: "M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M8 7.3v3.9M8 4.8v.4",
  ok: "M3 8.5 6.5 12 13 4.5",
  table: "M1.8 2.8h12.4v10.4H1.8ZM1.8 6.2h12.4M1.8 9.7h12.4M6 2.8v10.4",
  save: "M2.5 2.5h9l2 2v9h-11ZM5 2.5v3.5h5v-3.5M4.8 13.5V9.2h6.4v4.3",
  beside: "M1.8 2.8h12.4v10.4H1.8ZM8 2.8v10.4M10 5.5h2M10 8h2M10 10.5h2",
  below: "M1.8 2.8h12.4v10.4H1.8ZM1.8 8h12.4M4 10.6h6",
  more: "M3.5 8h.1M8 8h.1M12.5 8h.1",
  left: "M9.8 3.5 5.3 8l4.5 4.5",
  right: "M6.2 3.5 10.7 8l-4.5 4.5",
  history: "M3.2 5A5.8 5.8 0 1 1 2.2 8.6M2.6 2.2 3 5.2l3-.3M8 4.8V8.3l2.4 1.5",
  hand: "M10.7 2.6l2.7 2.7-7.6 7.6-3.4.7.7-3.4ZM9 4.3l2.7 2.7",
  undo: "M5.5 3 2.5 6l3 3M2.5 6h7a4 4 0 0 1 0 8H6",
  compare: "M2 3h5v10H2ZM9 3h5v10H9ZM3.5 6h2M3.5 8.5h2M10.5 6h2M10.5 10h2",
  point: "M2.5 2v11.5H14M2.5 11C7 11 6 5 13.5 4.5M4.5 2.8 13 12M8.6 7.3h.1",
  file: "M3.5 1.5h6l3 3v10h-9ZM9.5 1.5v3h3",
  supply: "M3 3.5h10M8 3.5v9",
  device: "M2 8h3M5 4.5v7M7 3.5v9M7 5h5V2.5M7 11h5v2.5",
  play: "M4.5 2.5v11l9-5.5Z",
  part: "M2 4.5V2h2.5M6.8 2h2.4M11.5 2H14v2.5M14 6.8v2.4M14 11.5V14h-2.5M9.2 14H6.8M4.5 14H2v-2.5M2 9.2V6.8M5.5 5.5h5v5h-5Z",
  spark: "M7.5 2.5 9 6.8l4.3 1.5L9 9.8 7.5 14 6 9.8 1.7 8.3 6 6.8ZM12.5 1.5v3M11 3h3",
};
const icon = (name, cls = "") =>
  make(
    "svg",
    { viewBox: "0 0 16 16", class: `icon ${cls}`.trim(), "aria-hidden": "true" },
    make("path", { d: ICONS[name] || ICONS.device }),
  );

// Shows `node` at a point of the window, moved so that all of it is in the window
function putAt(node, x, y) {
  node.hidden = false;
  const box = node.getBoundingClientRect();
  const [w, height] = [window.innerWidth, window.innerHeight];
  node.style.left = `${Math.max(4, Math.min(x, w - box.width - 6))}px`;
  node.style.top = `${Math.max(4, y + box.height > height - 6 ? Math.max(4, y - box.height - 8) : y)}px`;
}
