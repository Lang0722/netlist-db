// The terminal on the page, as the plugin has it: its size, and what it shows. A page that begins anew gets all of that once more.
const KEPT = 4 * 2 ** 20; // letters
const CLEAR = "\x1b[3J"; // what comes after it is all that is there

function screenOf(view) {
  let text = "", size;
  return {
    get size() { return size; }, // [columns, lines]; undefined: there was no page yet
    set size(now) { size = now; },
    out(more) {
      text += more;
      const clear = text.lastIndexOf(CLEAR);
      if (clear > 0) text = text.slice(clear);
      if (text.length > KEPT) text = text.slice(text.indexOf("\n", text.length - KEPT) + 1);
      view.tell("out", { text: more });
    },
    again: () => view.tell("out", { text }),
    clear() {
      text = "";
      view.tell("clear");
    },
  };
}

module.exports = { screenOf };
