// How the chat reads what is said: the Markdown of the agent, the steps of its work in plain words, and what a message of the
// person cites (cite.js). The terminal takes `namesIn` from here. Nothing here touches the page.
const Told = (() => {

// ------------------------------------------------------------------- Markdown

// A text in blocks: `{ is, source, … }`, where `is` is p, h (`level`), code (`language`), quote, list (`isCounted`, `from`), table
// or hr. The end can be missing: it is still being written
const FENCE = /^\s{0,3}(`{3,}|~{3,})\s*([\w+-]*)/, HEAD = /^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$/, RULE = /^\s{0,3}([-*_])(?:\s*\1){2,}\s*$/, QUOTE = /^\s{0,3}>\s?/, ITEM = /^(\s*)([-*+•]|\d{1,9}[.)])(\s+|$)/;
const DASHES = /^\s*\|?\s*:?-+:?\s*(?:\|\s*:?-+:?\s*)*\|?\s*$/;
const isTable = (lines, k) => lines[k].includes("|") && k + 1 < lines.length && lines[k + 1].includes("-") && lines[k + 1].includes("|") && DASHES.test(lines[k + 1]);
const isBegin = (lines, k) => [FENCE, HEAD, RULE, QUOTE].some((one) => one.test(lines[k])) || (ITEM.test(lines[k]) && lines[k].trim().length > 1) || isTable(lines, k);
const indentOf = (line) => /^\s*/.exec(line.replace(/\t/g, "    "))[0].length;
function cellsOf(line) {
  const cells = [""];
  let isCode = false;
  for (const { 0: one } of line.trim().replace(/^\|/, "").replace(/([^\\])\|$/, "$1").matchAll(/\\\||`+|[^\\`|]+|[^]/g)) {
    if (one[0] === "`") isCode = !isCode;
    if (one === "|" && !isCode) cells.push("");
    else cells[cells.length - 1] += one === "\\|" ? "|" : one;
  }
  return cells.map((one) => one.trim());
}
function blocksOf(text) {
  const lines = String(text).replace(/\r\n?/g, "\n").split("\n"), out = [];
  for (let k = 0; k < lines.length;) {
    const start = k, line = lines[k];
    let one, m;
    if (!line.trim()) { k++; continue; }
    if ((m = FENCE.exec(line))) {
      const end = new RegExp(`^\\s{0,3}${m[1][0]}{${m[1].length},}\\s*$`), code = [];
      for (k++; k < lines.length && !end.test(lines[k]); k++) code.push(lines[k]);
      one = { is: "code", language: m[2], text: code.join("\n") };
      k++;
    } else if ((m = HEAD.exec(line))) {
      one = { is: "h", level: m[1].length, text: m[2] };
      k++;
    } else if (RULE.test(line)) {
      one = { is: "hr" };
      k++;
    } else if (QUOTE.test(line)) {
      const inner = [];
      for (; k < lines.length && lines[k].trim() && (QUOTE.test(lines[k]) || !isBegin(lines, k)); k++) inner.push(lines[k].replace(QUOTE, ""));
      one = { is: "quote", blocks: blocksOf(inner.join("\n")) };
    } else if (isTable(lines, k)) {
      const head = cellsOf(line), sides = cellsOf(lines[k + 1]).map((dashes) => (/^:.*:$/.test(dashes) ? "center" : dashes.endsWith(":") ? "right" : "")), rows = [];
      for (k += 2; k < lines.length && lines[k].includes("|"); k++) rows.push(cellsOf(lines[k]));
      one = { is: "table", head, sides, rows };
    } else if ((m = ITEM.exec(line)) && line.trim().length > 1) {
      const own = indentOf(line), isCounted = /\d/.test(m[2]), items = [];
      for (; k < lines.length; k++) {
        const now = lines[k], item = ITEM.exec(now), indent = indentOf(now);
        if (item && indent <= own + 1 && !RULE.test(now)) {
          if (/\d/.test(item[2]) !== isCounted) break; // (another list)
          items.push([now.slice(item[0].length)]);
        } else if (!now.trim()) { // (it goes on if what comes next belongs to it)
          const next = lines.slice(k + 1).find((x) => x.trim());
          if (next === undefined || (indentOf(next) <= own && !(ITEM.test(next) && /\d/.test(ITEM.exec(next)[2]) === isCounted))) break;
          items[items.length - 1].push("");
        } else if (indent <= own && isBegin(lines, k)) break;
        else items[items.length - 1].push(now.replace(new RegExp(`^\\s{0,${own + Math.max(2, m[2].length + 1)}}`), ""));
      }
      one = { is: "list", isCounted, from: isCounted ? parseInt(m[2], 10) : 1, items: items.map((item) => blocksOf(item.join("\n"))) };
    } else {
      for (k++; k < lines.length && lines[k].trim() && !isBegin(lines, k); k++);
      one = { is: "p", text: lines.slice(start, k).map((x) => x.trim()).join("\n") };
    }
    out.push({ ...one, source: lines.slice(start, k).join("\n") });
  }
  return out;
}

// The text of a block: strings, and `{ is, inside }` for what is marked in it (b, i, s), `{ is: "code", text }`, `{ is: "a", url }`.
// A star or a line between letters is no mark: `w*l`, `net_a_b`
const MARKS = [
  [/(`+)([^]*?[^`])\1(?!`)/, (m) => ({ is: "code", text: m[2].replace(/^ (.*[^ ].*) $/, "$1") })],
  [/\\([\\`*_{}[\]()#+\-.!|<>~$])/, (m) => m[1]],
  [/\*\*(?=\S)([^]*?\S)\*\*(?!\*)/, (m) => ({ is: "b", inside: inlineOf(m[1]) })],
  [/(?<!\w)__(?=\S)([^]*?\S)__(?!\w)/, (m) => ({ is: "b", inside: inlineOf(m[1]) })],
  [/(?<![\w*])\*(?=[^\s*])([^*\n]*[^\s*])\*(?![\w*])/, (m) => ({ is: "i", inside: inlineOf(m[1]) })],
  [/(?<![\w_])_(?=[^\s_])([^_\n]*[^\s_])_(?![\w_])/, (m) => ({ is: "i", inside: inlineOf(m[1]) })],
  [/~~(?=\S)([^]*?\S)~~/, (m) => ({ is: "s", inside: inlineOf(m[1]) })],
  [/\[([^[\]\n]+)\]\((https?:\/\/[^\s)]+)\)/, (m) => ({ is: "a", url: m[2], inside: [m[1]] })],
  [/https?:\/\/[^\s<>()`"']*[^\s<>()`"'.,;:!?*]/, (m) => ({ is: "a", url: m[0], inside: [m[0]] })],
  [/<br\s*\/?>/i, () => "\n"],
  [/&(lt|gt|amp|quot|nbsp);/, (m) => ({ lt: "<", gt: ">", amp: "&", quot: "\"", nbsp: "\u00a0" })[m[1]]],
];
function inlineOf(text) {
  const out = [], add = (one) => (typeof one === "string" && typeof out[out.length - 1] === "string" ? (out[out.length - 1] += one) : one !== "" && out.push(one));
  const next = MARKS.map(([find]) => find.exec(text)); // where each mark comes first
  for (let at = 0; at < text.length;) {
    let first = -1;
    MARKS.forEach(([find], k) => {
      if (next[k] && next[k].index < at) { // (it was inside of another one)
        next[k] = new RegExp(find.source, `${find.flags}g`);
        next[k].lastIndex = at;
        next[k] = next[k].exec(text);
      }
      if (next[k] && (first < 0 || next[k].index < next[first].index)) first = k;
    });
    if (first < 0) { add(text.slice(at)); break; }
    const m = next[first];
    add(text.slice(at, m.index));
    add(MARKS[first][1](m));
    at = m.index + m[0].length;
  }
  return out;
}
// The same for a text that is still being written: a mark that has no end yet has it here, or the text would jump when it comes
function closed(text) {
  const fences = text.split("\n").filter((line) => FENCE.test(line)).length;
  if (fences % 2) return text;
  const last = text.slice(text.lastIndexOf("\n") + 1), plain = last.replace(/`[^`]*`/g, "");
  if (plain.includes("`")) return /`$/.test(last) ? text.slice(0, -1) : `${text}\``;
  if ((plain.match(/\*\*/g) || []).length % 2) return /\*\*$/.test(text) ? text.slice(0, -2) : `${text.replace(/\s+$/, "")}${/[^*]\*$/.test(text) ? "*" : "**"}`;
  if (/(^|\s)\*$/.test(last) && last.trim() !== "*") return text.slice(0, -1);
  return /(?<![\w*])\*(?=[^\s*])[^*]*$/.test(plain.replace(/\*\*[^]*?\*\*/g, "")) ? `${text.replace(/\s+$/, "")}*` : text;
}

// ---------------------------------------------------------- what the person said

const COMMANDS = { explain: "Explain", checks: "Go through the checks", testbench: "Write a test bench for", complete: "Complete the netlist at", review: "Review", compact: "Sum up what was said" };
const ADDED = /(?:^|\n\n)\((?:From the netlist ([^\n]+?): |(?=\S+(?: to \d+)? is a place in the text)|(I have (?:undone|made)) )([^\n]+)\)$/;
const ofWords = (words) => ((/^(?:an? |the whole )(block|cell|net(?:list)?|place)\b/.exec(words) || [])[1] || "device").replace("place", "text");
const shortOf = (full, words) => (/^a net \((\S+) in /.exec(words) || [])[1] || (ofWords(words) === "netlist" || ofWords(words) === "text" ? full.split("/").pop() : full.split(".").pop());
// A message as the page shows it: texts, and what it cites, `{ kind, name, full, words }`. What stands at its end for the agent
// alone is left out
function partsOf(message) {
  const all = [];
  let text = String(message).trim(), m;
  while ((m = ADDED.exec(text))) {
    text = text.slice(0, m.index);
    if (!m[2]) all.push(...m[3].split("; ").map((one) => { const [, full = "", words = ""] = /^(.*?) is (.*)$/.exec(one) || []; return { kind: ofWords(words), name: shortOf(full, words), full, words }; }).filter(({ full }) => full));
  }
  const [, name, rest] = /^\/(\w+)(?:\s+([^]*))?$/.exec(text) || [];
  if (COMMANDS[name]) text = `${COMMANDS[name]}${rest ? ` ${name === "checks" ? "of " : ""}${rest}` : name === "testbench" ? " it" : ""}`.replace(/ for it$/, "");
  all.sort((a, b) => b.full.length - a.full.length);
  const parts = [""];
  for (let at = 0; at < text.length;) {
    const one = !/[\w.<>[\]]/.test(text[at - 1] || " ") && all.find(({ full }) => text.startsWith(full, at) && !/^(?:[\w<[$#!:]|[.\-/]\w)/.test(text.slice(at + full.length)));
    if (one) parts.push(one, "");
    else parts[parts.length - 1] += text[at];
    at += one ? one.full.length : 1;
  }
  return parts.filter((one) => one !== "");
}
const wordsOf = (message) => partsOf(message).map((one) => (typeof one === "string" ? one : one.name)).join("");

// ------------------------------------------------------------- what the agent does

const base = (file) => String(file || "").split("/").pop(), level = (name) => (name === undefined ? "what is open" : name || "the top level");
// What it asks about the circuit (tools.js): `[while it does it, afterwards, what, the rest]`
const CIRCUIT = {
  overview: () => ["Looking at", "Looked at", "the whole netlist"],
  level: ({ path }) => ["Looking at", "Looked at", level(path)],
  net: ({ net }) => ["Following the net", "Followed the net", net],
  find: ({ text }) => ["Searching for", "Searched for", text],
  devices: ({ path, where }) => ["Going through the devices of", "Went through the devices of", path || "the whole netlist", where && `(${where})`],
  uses: ({ cell }) => ["Looking where", "Looked where", cell, "is used"],
  checks: ({ path }) => (path ? ["Reading the checks of", "Read the checks of", path] : ["Reading the checks", "Read the checks"]),
  text: ({ path }) => ["Reading the text of", "Read the text of", level(path)],
  simulation: () => ["Looking at", "Looked at", "what is simulated"],
  compare: ({ file }) => ["Comparing with", "Compared with", base(file) || "the other version"],
  show: ({ name }) => ["Showing", "Showed", name, "in the drawing"],
  open: ({ file }) => ["Opening", "Opened", base(file)],
};
const COMMAND = {
  read: ({ name, path }) => ["Reading", "Read", base(path || name) || "a file"],
  list_files: ({ path }) => ["Looking through the folder", "Looked through the folder", base(path)],
  search: ({ query, path }) => ["Searching for", "Searched for", query, path && `in ${base(path)}`],
};
function given(text) {
  try {
    return JSON.parse(text) || {};
  } catch {
    return {};
  }
}
// An event of the agent as a step of its work: `{ now, done, what, rest, isCommand }`; undefined: it is none
function stepOf(m) {
  const step = ([now, done, what, rest], more) => ({ now, done, what: what === undefined ? "" : String(what), rest: rest || "", ...more });
  if (m.type === "tool_call_begin") {
    const [, name] = /(?:^|_)circuit_([a-z]+)$/.exec(m.tool) || (/circuit/.test(m.server) ? ["", m.tool] : []);
    return CIRCUIT[name] ? step(CIRCUIT[name](typeof m.arguments === "string" ? given(m.arguments) : m.arguments || {})) : step(["Using", "Used", m.tool, m.server && `of ${m.server}`]);
  }
  if (m.type !== "exec_command_begin") return undefined;
  const [one] = m.parsed_cmd || [], text = (m.command || []).length > 2 && /^-\w*c$/.test(m.command[1]) ? m.command[2] : (m.command || []).join(" ");
  return one && COMMAND[one.type] && m.parsed_cmd.length === 1 ? step(COMMAND[one.type](one)) : step(["Running", "Ran", (one && one.cmd) || text], { isCommand: true });
}

// The lines of a change of a file: `[sign, line, number]`, with "…" between places that are far from each other
function linesOf({ type, content = "", unified_diff: difference = "" }) {
  if (type === "add" || type === "delete") return content.replace(/\n$/, "").split("\n").map((line, k) => [type === "add" ? "+" : "-", line, k + 1]);
  const out = [];
  let was = 0, now = 0;
  for (const line of difference.replace(/\n$/, "").split("\n")) {
    const head = /^@@ -(\d+)(?:,\d+)? \+(\d+)/.exec(line);
    if (head) {
      if (out.length) out.push(["…", "", 0]);
      [was, now] = [+head[1], +head[2]];
    } else if (now || was) {
      if (line[0] === "\\") continue;
      out.push([line[0] || " ", line.slice(1), line[0] === "-" ? was : now]);
      if (line[0] !== "+") was++;
      if (line[0] !== "-") now++;
    }
  }
  return out;
}

// ------------------------------------------------------- names in the text of the agent

// `ldo.sp:67`, `XLDO.XAMP.MPD2`, `net<3>`, `vdd!`, and what stands alone can be the name of a cell: `[{ word, at, whole }]`.
// `whole`: it is a part of this one, and only counts if that is no name
const WORD = /[\w~./][\w.\-/~!<>:#$()[\]+*]*/g;
function namesIn(text) {
  const out = [], add = (word, at, whole) => word.length > 1 && /[A-Za-z]/.test(word) && out.push({ word, at, whole });
  for (const { 0: found, index } of text.matchAll(WORD)) {
    let word = found.replace(/[.:,]+$/, "");
    if (!word.includes("(")) word = word.replace(/\).*$/, ""); // (`v(out)` is a name, and `out)` the end of a remark)
    add(word, index);
    if (/[/:+-]/.test(word)) for (const part of word.matchAll(/[^/:+-]+/g)) add(part[0], index + part.index, word); // (`mm1/mm0`)
  }
  return out;
}

return { blocksOf, inlineOf, closed, partsOf, wordsOf, stepOf, linesOf, namesIn };
})();
if (typeof module !== "undefined") module.exports = Told;
