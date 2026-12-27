// A unified difference put into a text. The agent sends one with its question whether it may change a file; the editor wants
// both texts to show them side by side. undefined: it does not fit the text (which is a newer one)
const linesOf = (text) => text.match(/[^\n]*\n|[^\n]+$/g) || []; // each with its end
function changed(text, difference) {
  const old = linesOf(text), out = [], given = difference.split("\n");
  let at = 0;
  for (let k = 0; k < given.length; k++) {
    const head = /^@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@/.exec(given[k]);
    if (!head) continue; // (the names of the files)
    let [was, now] = [head[2] ?? 1, head[3] ?? 1].map(Number);
    const start = was ? head[1] - 1 : +head[1]; // (it takes nothing: then it comes behind that line)
    if (start < at) return undefined;
    out.push(...old.slice(at, start));
    at = start;
    while (was > 0 || now > 0) {
      const line = given[++k];
      if (line === undefined) return undefined;
      const [sign, whole] = [line[0], line.slice(1) + ((given[k + 1] || "").startsWith("\\") ? "" : "\n")]; // `\ No newline at end of file`
      if (sign === "\\") continue;
      if (sign !== "+" && old[at++] !== whole) return undefined;
      if (sign !== "-") out.push(whole);
      if (sign !== "+") was--;
      if (sign !== "-") now--;
    }
  }
  return [...out, ...old.slice(at)].join("");
}

// The same difference the other way: it takes the change back
function reversed(difference) {
  let isIn = false; // (before the first `@@` there are the names of the files)
  return difference.split("\n").map((line) => {
    if (!line.startsWith("@@")) return isIn ? line.replace(/^[-+]/, (sign) => (sign === "+" ? "-" : "+")) : line;
    isIn = true;
    return line.replace(/^@@ -(\S+) \+(\S+) @@/, "@@ -$2 +$1 @@");
  }).join("\n");
}

module.exports = { changed, reversed };
