// The page on the left with the history of the netlist: the versions as Git lists its commits, and below them what the one in front has changed
// (versions.js makes both). ../side.js is the other end.
const at = { history: {}, front: {} }; // the last messages of the plugin
let isHere = false; // only the versions that have changed the open cell
const toHistory = (step, more) => api.postMessage({ type: "history", do: step, ...more });
const column = Versions.Column({
  history: toHistory, render: () => render(), copy: (text) => api.postMessage({ type: "copy", text }), open: () => api.postMessage({ type: "open" }),
  place: (cell, row = {}) => api.postMessage({ type: "place", cell, element: row.element, is: row.is }), only: (is) => { isHere = is; render(); },
});

// (the newest edit of a question has the id of the whole entry)
const nameOf = (one) => one && one.dataset.id && `${one.classList.contains("step") ? "step " : ""}${one.dataset.id}`;

let seen; // the version that was in front last: another one is moved into view
function render() {
  const had = nameOf(document.activeElement), { choices, list, about } = column.content(at.history, at.front, isHere), { id } = at.front.front || {};
  $("choices").hidden = !choices;
  $("choices").replaceChildren(...[choices || []].flat());
  $("versions").replaceChildren(...list);
  $("about").replaceChildren(...about.flat(Infinity).filter(Boolean));
  const now = $("versions").querySelector(".is-shown"), again = had && [...$("versions").querySelectorAll("button.version")].find((one) => nameOf(one) === had);
  if (again) again.focus({ preventScroll: true });
  if (id !== seen) $("about").scrollTop = 0;
  if (now && id !== seen) now.scrollIntoView({ block: "nearest" });
  seen = id;
}

// Up and down go through the versions, as in any list, and each one is shown
$("versions").addEventListener("keydown", (e) => {
  const by = { ArrowDown: 1, ArrowUp: -1 }[e.key], all = [...$("versions").querySelectorAll("button.version")], k = all.indexOf(document.activeElement);
  if (!by || k < 0) return;
  e.preventDefault();
  const next = all[k + by];
  if (!next) return;
  next.focus();
  next.click();
});
window.addEventListener("message", ({ data }) => {
  if (data.type === "history" && data.file !== at.history.file) [isHere, seen] = [false, undefined];
  if (data.type === "front" && data.isSame) data.changes = at.front.changes; // (they can be large, and are told once)
  at[data.type] = data;
  render();
});
render();
api.postMessage({ type: "ready" });
