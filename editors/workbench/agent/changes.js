// What has happened to the netlist, for the model: its versions, what one of them has changed, and what has happened to one device (circuit_history);
// what is different from another version, or from another file (circuit_compare); and what others have changed since the agent has (that comes with each
// message). The circuit plugin keeps the versions (its history.js).
const path = require("path");
const { lower, levelName } = require("./places");

const PAGE = 30, FEW = 6, LATELY = 5; // versions in one answer, lines of what each of them has changed in the circuit, and versions that come with a message
const LONG = 20000; // letters of what is different in a file
const WHO = { agent: "the agent", hand: "the person", back: "the person", virtuoso: "Virtuoso", program: "another program" }, IS_PLAIN = /^(First version here|Changed by |New netlist from )/; // a title that says who it was

// `know`, `find`: see places.js. `folder()`: where the agent works; `fileName(file)`, its name from there. `cut(text)`: as much of an answer as there is room for
function changesOf({ circuit, know, find, folder, fileName, cut }) {
  const library = () => circuit.library(), whole = (n) => n.toLocaleString("en-US"), count = (n, one) => `${whole(n)} ${one}${n === 1 ? "" : "s"}`;
  const shortId = (id) => id.slice(0, 8), flat = (text) => text.replace(/\s+/g, " ").trim(), few = (words, most) => (words.length > most ? [...words.slice(0, most - 1), `… and ${words.length - most + 1} more`] : words);
  const titleOf = ({ id, time, by, title, name }) => `${shortId(id)} ${library().Words.moment(time)}${name ? ` “${name}”` : ""}, ${IS_PLAIN.test(title) ? title : `${WHO[by] || by}: ${title}`}`;
  const nameOf = ({ id, time, name }) => `${name ? `“${name}”` : `the version of ${library().Words.moment(time)}`} (${shortId(id)})`;

  // ----------------------------------------------------------------------- the versions

  // All of them, and the place of the one that is meant: by the beginning of its id, or by the name that the person has given it
  async function versionOf(asked) {
    const all = await circuit.history.list(), text = lower(asked).replace(/^["“]|["”]$/g, "").trim(), named = all.findIndex(({ name }) => name && lower(name) === text), found = named >= 0 ? [all[named]] : text.length >= 4 ? all.filter(({ id }) => id.startsWith(text)) : [];
    if (found.length !== 1) throw new Error(`${found.length ? "Several versions begin" : "No version of this netlist begins"} with ${asked}, and none has that name. circuit_history without it has all of them.`);
    return [all, all.indexOf(found[0])];
  }
  async function history({ version, name, first = 1 }) {
    if (name !== undefined) return ofElement(name);
    if (version !== undefined) return about(...(await versionOf(version)));
    const all = await circuit.history.list(first + PAGE), rows = all.slice(first - 1, first - 1 + PAGE), turns = new Set();
    if (!all.length) return "No version of this netlist is kept: the person has switched the history off (the setting circuit.history), or it cannot be written.";
    if (!rows.length) throw new Error(`There are only ${count(all.length, "version")}.`);
    return cut([`The versions of ${fileName(circuit.state().deck)}, the newest first, each with what it has changed in the circuit:`, ...rows.flatMap((one) => {
      const isSame = one.turn && turns.has(one.turn), { words = ["(nobody has compared it with the one before)"] } = one;
      turns.add(one.turn);
      return [titleOf(one), ...[one.asked && !isSame && `for “${flat(one.asked)}”`, one.text && flat(one.text), ...few(one.by === "first" && !one.words ? [] : words, FEW)].filter(Boolean).map((line) => `  ${line}`)];
    }), all.length >= first + PAGE && `There are older ones: first=${first + PAGE}.`].filter(Boolean).join("\n"));
  }
  // One of them, with its text
  async function about(all, k) {
    const one = all[k], before = all[k + 1], texts = before ? await circuit.history.textsOf(before.id, one.id, LONG) : {};
    return cut([titleOf(one), one.asked && `The person had asked: “${one.asked}”`, one.text, one.words && `In the circuit: ${one.words.length > 1 ? "\n" : ""}${one.words.join("\n")}`, !before && "It is the first one: what was there before is not known.",
      ...Object.entries(texts).map(([file, { type, content, unified_diff: text }]) => (type === "update" && text !== undefined ? `\n${fileName(file)}, was → now:\n${text.trimEnd()}` : `\n${fileName(file)} ${type === "update" ? "is different in very many lines" : type === "delete" ? "is gone" : `is new in it${content === undefined ? "" : `, with ${count(content.split("\n").length, "line")}`}`}`))].filter(Boolean).join("\n"));
  }
  // What has happened to one device or block. (Its cell can stand in many places: that is the same one)
  async function ofElement(name) {
    const { Words } = library(), { at, what, element } = await find(name);
    if (!what || !element) throw new Error(`${name} is ${what ? "a net" : "a cell or a level"}: name a device or a block. circuit_history without a name has all that was changed.`);
    const { cell = "" } = await know("children", at), { found: all, unknown } = await circuit.history.ofElement(cell, element.name), where = `${element.name} ${cell ? `in the cell ${cell}` : `in ${levelName("")}`}`;
    const left = unknown > 0 && `Not known for ${count(unknown, "version")}: nobody has compared ${unknown > 1 ? "them with the ones" : "it with the one"} before, or very much was different. circuit_compare with an earlier version shows what is different since then.`;
    if (!all.length) return left ? `Nothing is known to have happened to ${where}. ${left}` : `Nothing has happened to ${where} since the history of this netlist began.`;
    return cut([`What has happened to ${where}, the newest first:`, ...all.map(({ version, row }) => `${titleOf(version)}: ${row.is === "new" ? `it is new${row.about ? `, ${row.about}` : ""}` : row.is === "renamed" ? `${row.was} is ${row.element} now` : Words.steps(row).map(Words.stepWords).join(", ") || "values of the layout"}`), left].filter(Boolean).join("\n"));
  }

  // ------------------------------------------------------------------ what is different

  // From an earlier `version`, or from the netlist in `file`. Without both: what the person has in front now
  async function compare({ file, version }) {
    const { Words } = library(), { deck, changes: shown } = circuit.state(), name = file && path.resolve(folder(), file), [all, k] = version === undefined ? [] : await versionOf(version);
    if (name && all) throw new Error("Give a file or a version, not both.");
    if (!name && !all && !shown) throw new Error("No other version is open. Give the file of one, or an earlier version of this netlist: circuit_history has them.");
    const changes = name ? await know("compare", name) : all ? await circuit.history.changesSince(all[k].id) : shown;
    if (changes.error) throw new Error(changes.error);
    if (name) circuit.compare(name); // the person sees it, too
    const cells = changes.cells.slice(0, 60).map(({ cell, path: at, copies, rows, count: number, ports, defaults = [] }) => [
      `${cell ? `Cell ${cell}` : "The top level"}${at ? ` (${at}${copies > 1 ? `, ${copies} copies` : ""})` : ""}: ${count(number, "difference")}`,
      ports && `  ports: ${[ports.new.length && `new ${ports.new.join(" ")}`, ports.gone.length && `gone ${ports.gone.join(" ")}`, ports.order && "another order"].filter(Boolean).join(", ")}`,
      ...defaults.map(([name, was, now]) => `  parameter ${name}: ${was || "none"} → ${now || "none"}`),
      ...rows.slice(0, 60).map((r) => `  ${r.is} ${r.element}${r.line ? ` (line ${r.line})` : ""}: ${r.is === "new" || r.is === "gone" ? r.about : [...Words.changes(r).map(([what, was, now]) => `${what} ${was || "none"} → ${now || "none"}`), r.layout && "values of the layout"].filter(Boolean).join("; ")}`),
      rows.length > 60 && `  … ${rows.length - 60} more`]);
    const others = [["New cells", changes.new], ["Cells that are gone", changes.gone]].filter(([, all]) => all.length).map(([words, all]) => `${words}: ${all.slice(0, 100).map((one) => one.cell || "the top level").join(", ")}`);
    const commands = [...changes.params, ...changes.lines.map(([was, now]) => ["line", was, now])].map(([name, was, now]) => `${name}: ${was || "none"} → ${now || "none"}`);
    const said = [...cells.flat(), ...others, ...commands].filter(Boolean);
    return cut([`${deck}, compared with ${all ? nameOf(all[k]) : name || shown.file ? `the older ${name || shown.file}` : shown.name} (was → now):`, ...(said.length ? said : ["The circuit is the same."])].join("\n"));
  }

  // ------------------------------------------------------------------ with each message

  // What is compared in the drawing. (What the agent itself has changed is shown there without a question: that is no news)
  const shown = () => { const { changes, since } = circuit.state(); return changes && !(since && !since.isAsked) ? changes.file || changes.name : undefined; };
  // What others have changed since the agent has changed the netlist last
  async function news() {
    const all = await circuit.history.list(PAGE).catch(() => []), k = all.findIndex(({ by }) => by === "agent"), since = k > 0 ? all.slice(0, k) : [];
    return since.length ? [`Changed since the agent has changed it last${since.length > LATELY ? ` (${count(since.length, "version")}, circuit_history has them)` : ""}:`, ...since.slice(0, LATELY).map((one) => `- ${[titleOf(one), ...few(one.words || [], FEW)].join("; ")}`)] : [];
  }

  return { history, compare, shown, news };
}

module.exports = { changesOf };
