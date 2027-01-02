// What has happened to the netlist, for the model: its versions, what one of them has changed, and
// what has happened to one device (circuit_history); what is different from one of them, or from
// what the person has in front (circuit_compare); and what others have changed since the agent has
// (that comes with each message). The circuit plugin keeps the versions (its history.js).
const { levelName } = require("./places");

const PAGE = 30;
const FEW = 6;
// versions in one answer, lines of what each of them has changed in the circuit, and versions that
// come with a message
const LATELY = 5;
const LONG = 20000; // letters of what is different in a file
const WHO = {
  agent: "the agent",
  hand: "the person",
  back: "the person",
  virtuoso: "Virtuoso",
  program: "another program",
};
// a title that says who it was
const IS_PLAIN = /^(First version here|Changed by |New netlist from )/;

// `find`: see places.js. `ask(…question)`: the engine; `folder()`: where the agent works;
// `fileName(file)`, its name from there. `cut(text)`: as much of an answer as there is room for
function changesOf({ circuit, ask, find, folder, fileName, cut }) {
  const library = () => circuit.library();
  const whole = (n) => n.toLocaleString("en-US");
  const count = (n, one) => `${whole(n)} ${one}${n === 1 ? "" : "s"}`;
  const shortId = (id) => id.slice(0, 8);
  const flat = (text) => text.replace(/\s+/g, " ").trim();
  const few = (words, most) =>
    words.length > most
      ? [...words.slice(0, most - 1), `… and ${words.length - most + 1} more`]
      : words;
  const titleOf = ({ id, time, by, title, name }) =>
    `${shortId(id)} ${library().Words.moment(time)}${name ? ` “${name}”` : ""}, ${IS_PLAIN.test(title) ? title : `${WHO[by] || by}: ${title}`}`;
  const nameOf = ({ id, time, name }) =>
    `${name ? `“${name}”` : `the version of ${library().Words.moment(time)}`} (${shortId(id)})`;

  // ----------------------------------------------------------------------- the versions

  // All of them, and the place of the one that is meant: by the beginning of its id, or by the name
  // that the person has given it
  async function versionOf(asked) {
    const all = await circuit.history.list();
    const text = asked
      .toLowerCase()
      .replace(/^["“]|["”]$/g, "")
      .trim();
    const named = all.findIndex(({ name }) => name && name.toLowerCase() === text);
    const found =
      named >= 0
        ? [all[named]]
        : text.length >= 4
          ? all.filter(({ id }) => id.startsWith(text))
          : [];
    if (found.length !== 1) {
      throw new Error(
        `${found.length ? "Several versions begin" : "No version of this netlist begins"} with ${asked}, and none has that name. circuit_history without it has all of them.`,
      );
    }
    return [all, all.indexOf(found[0])];
  }
  async function history({ version, name, first = 1 }) {
    if (name !== undefined) return ofElement(name);
    if (version !== undefined) return about(...(await versionOf(version)));
    const all = await circuit.history.list(first + PAGE);
    const rows = all.slice(first - 1, first - 1 + PAGE);
    const turns = new Set();
    if (!all.length) {
      return "No version of this netlist is kept: the person has switched the history off (the setting circuit.history), or it cannot be written.";
    }
    if (!rows.length) throw new Error(`There are only ${count(all.length, "version")}.`);
    return cut(
      [
        `The versions of ${fileName(circuit.state().deck)}, the newest first, each with what it has changed in the circuit:`,
        ...rows.flatMap((one) => {
          const isSame = one.turn && turns.has(one.turn);
          const { words = ["(nobody has compared it with the one before)"] } = one;
          turns.add(one.turn);
          return [
            titleOf(one),
            ...[
              one.asked && !isSame && `for “${flat(one.asked)}”`,
              one.text && flat(one.text),
              ...few(one.by === "first" && !one.words ? [] : words, FEW),
            ]
              .filter(Boolean)
              .map((line) => `  ${line}`),
          ];
        }),
        all.length >= first + PAGE && `There are older ones: first=${first + PAGE}.`,
      ]
        .filter(Boolean)
        .join("\n"),
    );
  }
  // One of them, with its text
  async function about(all, k) {
    const one = all[k];
    const before = all[k + 1];
    const texts = before ? await circuit.history.textsOf(before.id, one.id, LONG) : {};
    return cut(
      [
        titleOf(one),
        one.asked && `The person had asked: “${one.asked}”`,
        one.text,
        one.words && `In the circuit: ${one.words.length > 1 ? "\n" : ""}${one.words.join("\n")}`,
        !before && "It is the first one: what was there before is not known.",
        ...Object.entries(texts).map(([file, { type, content, unified_diff: text }]) =>
          type === "update" && text !== undefined
            ? `\n${fileName(file)}, was → now:\n${text.trimEnd()}`
            : `\n${fileName(file)} ${type === "update" ? "is different in very many lines" : type === "delete" ? "is gone" : `is new in it${content === undefined ? "" : `, with ${count(content.split("\n").length, "line")}`}`}`,
        ),
      ]
        .filter(Boolean)
        .join("\n"),
    );
  }
  // What has happened to one device or block. (Its cell can stand in many places: that is the same
  // one)
  async function ofElement(name) {
    const { Words } = library();
    const { at, what: { part, net } = {} } = await find(name);
    if (part === undefined) {
      throw new Error(
        `${name} is ${net !== undefined ? "a net" : "a cell or a level"}: name a device or a block. circuit_history without a name has all that was changed.`,
      );
    }
    const { cell = "" } = await ask("children", at);
    const { found: all, unknown } = await circuit.history.ofElement(cell, part);
    const where = `${part} ${cell ? `in the cell ${cell}` : `in ${levelName("")}`}`;
    const left =
      unknown > 0 &&
      `Not known for ${count(unknown, "version")}: nobody has compared ${unknown > 1 ? "them with the ones" : "it with the one"} before, or very much was different. circuit_compare with an earlier version shows what is different since then.`;
    if (!all.length) {
      return left
        ? `Nothing is known to have happened to ${where}. ${left}`
        : `Nothing has happened to ${where} since the history of this netlist began.`;
    }
    return cut(
      [
        `What has happened to ${where}, the newest first:`,
        ...all.map(
          ({ version, row }) =>
            `${titleOf(version)}: ${row.is === "new" ? `it is new${row.about ? `, ${row.about}` : ""}` : row.is === "renamed" ? `${row.was} is ${row.element} now` : Words.steps(row).map(Words.stepWords).join(", ") || "values of the layout"}`,
        ),
        left,
      ]
        .filter(Boolean)
        .join("\n"),
    );
  }

  // ------------------------------------------------------------------ what is different

  // From an earlier `version`, or without one from what the person has in front now. Only in this
  // `cell`, from the difference `first` on
  async function since({ version, cell = "", first = 1 }) {
    const { changes: shown } = circuit.state();
    const [all, k] = version === undefined ? [] : await versionOf(version);
    const question = (name) => ["told", name, folder(), cell, first];
    if (!all && !shown) {
      throw new Error(
        "No other version is open. Give the file of one, or an earlier version of this netlist: circuit_history has them.",
      );
    }
    const { text, isError, error } = all
      ? await circuit.history.askSince(all[k].id, ...question(nameOf(all[k])))
      : await ask(...question(shown.name));
    if (isError || error) throw new Error(text || error);
    return text;
  }

  // ------------------------------------------------------------------ with each message

  // What is compared in the drawing. (What the agent itself has changed is shown there without a
  // question: that is no news)
  const shown = () => {
    const { changes, since } = circuit.state();
    return changes && !(since && !since.isAsked) ? changes.name : undefined;
  };
  // What others have changed since the agent has changed the netlist last
  async function news() {
    const all = await circuit.history.list(PAGE).catch(() => []);
    const k = all.findIndex(({ by }) => by === "agent");
    const since = k > 0 ? all.slice(0, k) : [];
    return since.length
      ? [
          `Changed since the agent has changed it last${since.length > LATELY ? ` (${count(since.length, "version")}, circuit_history has them)` : ""}:`,
          ...since
            .slice(0, LATELY)
            .map((one) => `- ${[titleOf(one), ...few(one.words || [], FEW)].join("; ")}`),
        ]
      : [];
  }

  return { history, since, shown, news };
}

module.exports = { changesOf };
