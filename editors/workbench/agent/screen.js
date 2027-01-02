// The terminal on the page, as the plugin has it: its size, and what it shows. A page that begins
// anew gets all of that once more.
const KEPT = 4 * 2 ** 20; // letters
const CLEAR = "\x1b[3J"; // what comes after it is all that is there

function screenOf(view) {
  let text = "";
  let size;
  // the last letters of `text`: a CLEAR can come in two pieces. (To look into `text` itself would
  // copy all of it for each piece)
  let end = "";
  return {
    get size() {
      return size;
    }, // [columns, lines]; undefined: there was no page yet
    set size(now) {
      size = now;
    },
    out(more) {
      const last = end + more;
      const clear = last.lastIndexOf(CLEAR);
      text = clear < 0 ? text + more : last.slice(clear);
      end = last.slice(1 - CLEAR.length);
      // (now and then, for the same reason)
      if (text.length > 1.25 * KEPT) text = text.slice(text.indexOf("\n", text.length - KEPT) + 1);
      view.tell("out", { text: more });
    },
    again: () => view.tell("out", { text }),
    clear() {
      text = end = "";
      view.tell("clear");
    },
  };
}

module.exports = { screenOf };
