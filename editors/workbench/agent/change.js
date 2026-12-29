// A unified difference put into a text. The agent sends one with its question whether it may change a file; the editor wants
// both texts to show them side by side. undefined: it does not fit the text (which is a newer one). A netlist can have millions of
// lines: so those that stay are not looked at one by one, only counted.
function changed(text, difference) {
  const out = [], given = difference.split("\n");
  let [at, line] = [0, 0]; // so much of the text is done: letters, lines
  const next = () => text.indexOf("\n", at) + 1 || text.length; // where the line after this one begins
  for (let k = 0; k < given.length; k++) {
    const head = /^@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@/.exec(given[k]);
    if (!head) continue; // (the names of the files)
    let [was, now] = [head[2] ?? 1, head[3] ?? 1].map(Number);
    const from = at, start = was ? head[1] - 1 : +head[1]; // (it takes nothing: then it comes behind that line)
    if (start < line) return undefined;
    for (; line < start; line++) {
      if (at === text.length) return undefined;
      at = next();
    }
    out.push(text.slice(from, at));
    while (was > 0 || now > 0) {
      const one = given[++k];
      if (one === undefined) return undefined;
      const [sign, whole] = [one[0], one.slice(1) + ((given[k + 1] || "").startsWith("\\") ? "" : "\n")]; // `\ No newline at end of file`
      if (sign === "\\") continue;
      if (sign !== "+") {
        if (text.slice(at, next()) !== whole) return undefined;
        [at, line] = [at + whole.length, line + 1];
        was--;
      }
      if (sign !== "-") {
        out.push(whole);
        now--;
      }
    }
  }
  return out.join("") + text.slice(at);
}

module.exports = { changed };
