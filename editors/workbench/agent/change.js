// A change of a text, as a unified difference. The agent sends one with its question whether it may
// change a file, and again when it does. The drawing wants the new text of it, the editor what is
// to be replaced, and the terminal several of them as one. Lines count from 0 here.
const MOST = 2000; // lines of an excerpt
const AROUND = 3; // lines that stand around a change
const PATIENCE = 250000; // pairs of lines that are compared one by one

// Its lines in groups, `[{ line, was, now, isSame }]`: from this line on the text has the lines
// `was`, and they become `now`. `isSame`: they stay, they only stand around a change. Each line has
// its end; only the last one of a text can be without
function partsOf(difference) {
  const parts = [];
  const given = difference.split("\n");
  for (let k = 0; k < given.length; k++) {
    const head = /^@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@/.exec(given[k]);
    if (!head) continue; // (the names of the files)
    let [was, now] = [head[2] ?? 1, head[3] ?? 1].map(Number);
    let line = was ? head[1] - 1 : +head[1];
    let part; // (it takes nothing: then it comes behind that line)
    while (was > 0 || now > 0) {
      const one = given[++k];
      if (one === undefined) throw new Error("the difference is cut off");
      if (one[0] === "\\") continue; // `\ No newline at end of file`
      const isOld = one[0] !== "+";
      const isNew = one[0] !== "-";
      const isSame = isOld && isNew;
      const text = one.slice(1) + ((given[k + 1] || "")[0] === "\\" ? "" : "\n");
      if (!part || part.isSame !== isSame) parts.push((part = { line, was: [], now: [], isSame }));
      if (isOld) {
        part.was.push(text);
        line++;
        was--;
      }
      if (isNew) {
        part.now.push(text);
        now--;
      }
    }
  }
  if (!parts.length) throw new Error("there is no difference");
  return parts;
}
// The first line that is different
const placeOf = (difference) => partsOf(difference).find(({ isSame }) => !isSame).line;

// The new text; undefined: the difference does not fit the text (which is a newer one). A netlist
// can have millions of lines: so those between the changes are not looked at one by one, only
// counted
function changed(text, difference) {
  const out = [];
  // so much of the text is passed: letters, lines. Up to `from` it is in `out`
  let [at, line, from] = [0, 0, 0];
  for (const { line: start, was, now } of partsOf(difference)) {
    for (; line < start && at < text.length; line++) at = text.indexOf("\n", at) + 1 || text.length;
    const old = was.join("");
    const end = at + old.length;
    if (
      line !== start ||
      !text.startsWith(old, at) ||
      (old && !old.endsWith("\n") && end < text.length)
    ) {
      return undefined;
    }
    out.push(text.slice(from, at), now.join(""));
    [at, line, from] = [end, line + was.length, end];
  }
  return out.join("") + text.slice(from);
}

// The same for a text in the editor: what is to be replaced in it, `[{ range: [line, column, last
// line, column], text }]`. That is only what is different, or the cursor would go to the end of it.
// An editor keeps the line ends of a file apart, and a mark of its encoding at the beginning: so
// they do not count
function editsOf(document, difference) {
  const edits = [];
  for (const { line, was, now } of partsOf(difference)) {
    const [old, text] = [was, now].map((all) =>
      all
        .join("")
        .replace(/\r\n/g, "\n")
        .slice(line === 0 && (all[0] || "")[0] === "\ufeff" ? 1 : 0),
    );
    const lines = old.split("\n");
    const rest = lines.pop();
    const next = line + lines.length;
    if (
      next >= document.lineCount ||
      lines.some((one, k) => document.lineAt(line + k).text !== one)
    ) {
      return undefined;
    }
    if (rest && (document.lineAt(next).text !== rest || next < document.lineCount - 1)) {
      return undefined;
    } // (a line without an end is the last one)
    if (old === text) continue;
    const most = Math.min(old.length, text.length);
    const placeAt = (at) => {
      const above = old.slice(0, at).split("\n");
      return [line + above.length - 1, above.at(-1).length];
    };
    let [start, end] = [0, 0];
    while (start < most && old[start] === text[start]) start++;
    while (end < most - start && old[old.length - 1 - end] === text[text.length - 1 - end]) end++;
    // (a letter that has two halves stays whole)
    if (/[\ud800-\udbff]/.test(old[start - 1])) start--;
    if (/[\udc00-\udfff]/.test(old[old.length - end])) end--;
    edits.push({
      range: [...placeAt(start), ...placeAt(old.length - end)],
      text: text.slice(start, text.length - end),
    });
  }
  return edits;
}

// Only the places where it is different, of a text that is too large to stand beside the new one:
// `{ was, now, line }`, both texts and their first line that is different. Above each place a
// comment says which line it is
function excerptsOf(difference) {
  const [was, now] = [[], []];
  const both = (text) => {
    was.push(text);
    now.push(text);
  };
  let next;
  let line;
  let more = 0; // (`more`: changed lines that have no room)
  for (const part of partsOf(difference)) {
    const room = MOST - Math.max(was.length, now.length);
    const isFull = room <= 0;
    if (!part.isSame) {
      more += Math.max(0, Math.max(part.was.length, part.now.length) - Math.max(0, room));
    }
    if (isFull) continue;
    if (part.line !== next) {
      both(`${next === undefined ? "" : "\n"}* ---------- line ${part.line + 1} ----------\n`);
    }
    if (!part.isSame) line ??= was.length;
    for (const text of part.was.slice(0, room)) was.push(text);
    for (const text of part.now.slice(0, room)) now.push(text);
    next = part.line + part.was.length;
  }
  if (more) both(`\n* ---------- and ${more} more lines that are different ----------\n`);
  return { was: was.join(""), now: now.join(""), line };
}

// ------------------------------------------------------------------------------- several changes
// of one file

// All of them, `[{ type, content | unified_diff }]` in their order, as one; undefined: nothing is
// different in the end. The text is not needed for that, and nobody has it in a saved conversation:
// what the differences say of it is known, and of the rest how many lines it has
function joined(changes) {
  const before = new Map(); // lines of the text before all of them, as far as they are known
  let pieces = [{ from: 0, to: Infinity }];
  let isNew = false;
  // the text as it is then: lines of the one before from one on (`to`: behind them), or a line that
  // is known, `{ text, from }`; a new one is without `from`
  let last;
  try {
    for (const one of changes) {
      if (one.type === "update") {
        pieces = one.unified_diff ? applied(pieces, one.unified_diff, before) : pieces;
      } // (or it only has another name)
      else pieces = one.type === "add" ? linesOf(one.content).map((text) => ({ text })) : [];
      if (one === changes[0]) isNew = one.type === "add";
      last = one.type === "update" ? last : one.type;
    }
  } catch {
    return changes.length > 1
      ? { type: "update", unified_diff: changes.map((one) => one.unified_diff || "").join("") }
      : changes[0]; // (somebody else has changed it meanwhile)
  }
  if (last === "add") return { type: "add", content: pieces.map(({ text }) => text).join("") };
  if (last === "delete") return isNew ? undefined : changes.at(-1);
  const difference = written(rowsOf(pieces, before));
  return difference ? { type: "update", unified_diff: difference } : undefined;
}
const linesOf = (text = "") => text.match(/[^\n]*\n|[^\n]+$/g) || [];

function applied(pieces, difference, before) {
  const out = [];
  const sizeOf = ({ from, to }) => (to === undefined ? 1 : to - from);
  let k = 0;
  let at = 0; // the piece that is next, and its first line
  function take(most) {
    const one = pieces[k];
    if (!one) throw new Error("the text has no such line");
    const isAll = sizeOf(one) <= most;
    if (isAll) k++;
    else pieces[k] = { from: one.from + most, to: one.to };
    return isAll ? one : { from: one.from, to: one.from + most };
  }
  pieces = [...pieces];
  for (const { line, was, now, isSame } of partsOf(difference)) {
    while (at < line) {
      out.push(take(line - at));
      at += sizeOf(out.at(-1));
    }
    for (let n = 0; n < was.length;) {
      const one = take(was.length - n);
      for (let m = 0; m < sizeOf(one); m++, n++) {
        const from = one.to === undefined ? one.from : one.from + m;
        const text = was[n];
        if (one.text !== undefined && one.text !== text) {
          throw new Error("the text has another line there");
        }
        if (from !== undefined) before.set(from, text);
        if (isSame) out.push({ text, from });
      }
    }
    at += was.length;
    if (!isSame) for (const text of now) out.push({ text });
  }
  return out.concat(pieces.slice(k));
}
// What has become of the text before, line by line: `[sign, text]` with the signs of a difference;
// or `[undefined, n]`: n lines that are the same, and nobody knows them
function rowsOf(pieces, before) {
  const rows = [];
  let next = 0;
  // the line of the text before that comes next; and the lines that have gone and come at one place
  let [was, now] = [[], []];
  const close = () => {
    for (const row of least(was, now)) rows.push(row);
    [was, now] = [[], []];
  };
  for (const { text, from, to } of pieces) {
    if (from === undefined) {
      now.push(text);
      continue;
    }
    for (; next < from; next++) was.push(before.get(next));
    close();
    rows.push(to === undefined ? [" ", text] : [undefined, to - from]);
    next = to ?? from + 1;
  }
  close();
  return rows;
}
// The least that is different between these lines. (They can have been changed, and changed back)
function least(was, now) {
  let [start, end] = [0, 0];
  const most = Math.min(was.length, now.length);
  while (start < most && was[start] === now[start]) start++;
  while (end < most - start && was[was.length - 1 - end] === now[now.length - 1 - end]) end++;
  const [a, b] = [was, now].map((all) => all.slice(start, all.length - end));
  const same = (all) => all.map((text) => [" ", text]);
  const rows = [];
  if (a.length * b.length <= PATIENCE) {
    // how many lines are the same from there on
    const long = Array.from({ length: a.length + 1 }, () => new Uint32Array(b.length + 1));
    for (let i = a.length - 1; i >= 0; i--) {
      for (let j = b.length - 1; j >= 0; j--) {
        long[i][j] =
          a[i] === b[j] ? long[i + 1][j + 1] + 1 : Math.max(long[i + 1][j], long[i][j + 1]);
      }
    }
    let [i, j] = [0, 0];
    while (i < a.length || j < b.length) {
      if (i < a.length && j < b.length && a[i] === b[j]) {
        rows.push([" ", a[i++]]);
        j++;
      } else if (i < a.length && (j === b.length || long[i + 1][j] >= long[i][j + 1])) {
        rows.push(["-", a[i++]]);
      } else rows.push(["+", b[j++]]);
    }
  } else {
    for (const [sign, all] of [
      ["-", a],
      ["+", b],
    ]) {
      for (const text of all) rows.push([sign, text]);
    }
  }
  return [...same(was.slice(0, start)), ...rows, ...same(was.slice(was.length - end))];
}
// These rows as a unified difference; "": there is none
function written(rows) {
  const isSeen = new Uint8Array(rows.length);
  rows.forEach(([sign], k) => {
    if (sign === "-" || sign === "+") {
      for (const way of [-1, 1]) {
        for (let n = 0, at = k; n <= AROUND && rows[at] && rows[at][0]; n++, at += way) {
          isSeen[at] = 1;
        }
      }
    }
  });
  const out = [];
  let [was, now] = [0, 0];
  let head; // how many lines of both are passed
  const close = () => {
    if (head) {
      out[head.at] =
        `@@ -${head.was + (was > head.was)},${was - head.was} +${head.now + (now > head.now)},${now - head.now} @@\n`;
    }
    head = undefined;
  };
  rows.forEach(([sign, text], k) => {
    if (!isSeen[k]) close();
    else {
      head ||= { at: out.push("") - 1, was, now };
      out.push(sign, text, text.endsWith("\n") ? "" : "\n\\ No newline at end of file\n");
    }
    const size = sign ? 1 : text;
    if (sign !== "+") was += size;
    if (sign !== "-") now += size;
  });
  close();
  return out.join("");
}

// How many lines a change brings and takes, `[new, gone]`
// (the names of the files can stand above)
const placesIn = (difference) => linesOf(difference.slice(Math.max(0, difference.search(/^@@ /m))));
function countsOf({ type, content, unified_diff: difference = "" }) {
  if (type !== "update") {
    return type === "add" ? [linesOf(content).length, 0] : [0, linesOf(content).length];
  }
  return ["+", "-"].map((sign) => placesIn(difference).filter((line) => line[0] === sign).length);
}
// As much of a change as has room in so many lines: `[change, how many lines of it are left out
// that are different]`
function fitting(change, most) {
  const { type, content = "", unified_diff: difference = "" } = change;
  const all = type === "update" ? placesIn(difference) : linesOf(content);
  if (all.length <= most) return [change, 0];
  if (type !== "update") {
    return [{ ...change, content: all.slice(0, most).join("") }, all.length - most];
  }
  const few = all.slice(0, most);
  const at = few.findLastIndex((line) => line.startsWith("@@ "));
  const own = few.slice(at + 1);
  const [, was, now] = /^@@ -(\d+)\S* \+(\d+)/.exec(few[at] || "") || [];
  const count = (sign) => own.filter((line) => line[0] === " " || line[0] === sign).length;
  if (was) few[at] = `@@ -${was},${count("-")} +${now},${count("+")} @@\n`;
  const isChange = (line) => /^[-+]/.test(line);
  return [
    {
      ...change,
      unified_diff: few.slice(0, own.some(isChange) ? undefined : Math.max(0, at)).join(""),
    },
    all.slice(most).filter(isChange).length,
  ];
}

module.exports = { changed, editsOf, excerptsOf, placeOf, joined, countsOf, fitting };
