// What an agent can ask about the circuit that is open. What it can ask about any netlist is
// defined in the library, once for all programs (src/agent), and the engine answers that. Here is
// what only this window knows: what the person has selected and sees, and what has happened to the
// netlist.
//
// `circuit` is the interface of the circuit plugin (the end of its extension.js). `folder()`: where
// the agent works; files in it are named from there.
const fs = require("fs");
const path = require("path");
const { aboutOf, PROMPTS } = require("./about");
const { changesOf } = require("./changes");
const { placesOf, levelName } = require("./places");

const MOST = 30000; // letters of an answer
function cut(text) {
  const end = text.lastIndexOf("\n", MOST);
  return text.length > MOST
    ? `${text.slice(0, end > MOST / 2 ? end : MOST)}\n… cut here: ask for a smaller part.`
    : text;
}

const sentence = (text) => text[0].toUpperCase() + text.slice(1);
const string = (description) => ({ type: "string", description });
const yes = (description) => ({ type: "boolean", description });
// `files`: those of its arguments that name a file. The agent asks the person before one is read,
// where that is needed
const tool = (name, description, properties, required = [], files = []) => ({
  name,
  description,
  schema: { type: "object", properties, required, additionalProperties: false },
  readOnly: true,
  files,
  writes: [],
});
const OWN = [
  tool(
    "circuit_show",
    "Shows something to the person in the schematic, selected and lit: a device, a block, a net or a cell, or several devices, blocks and nets of one level, such as all that form a mirror or a bias circuit.",
    {
      names: {
        type: "array",
        items: { type: "string" },
        minItems: 1,
        description:
          "Path of an instance or a device (X1.M3), full name of a net, or name of a cell. Several: all in the same level",
      },
      alone: yes(
        "Draw nothing else of the level. Good for a part of a large one; the person can draw the rest again",
      ),
      inside: yes("Of one block: show what is in it, not the block itself"),
    },
    ["names"],
  ),
  tool(
    "circuit_history",
    "What has happened to the netlist. Each change of it is kept as a version by itself, whoever made it (the agent, the person, Virtuoso, another program): when, by whom, for which question, why, and what it has changed in the circuit. With `version`, one of them with its text; with `name`, all that has happened to one device or block. Use it to find out when and why something became what it is, what you did before, and what to write to take a change back.",
    {
      version: string("One of them: the beginning of its id, or its name"),
      name: string("Path of a device or a block (X1.M3): only what has happened to it"),
      first: {
        type: "integer",
        minimum: 1,
        description: "The first version to list, from 1, which is the newest",
      },
    },
  ),
  tool(
    "circuit_open",
    "Opens another netlist in the workbench, in place of the one that is open. Only when the person wants to see it.",
    { file: string("The file") },
    ["file"],
    ["file"],
  ),
];
// What the window adds to tools of the library: another argument each, and what that is for
const MORE = {
  circuit_level: {
    properties: {
      selected: yes(
        "Only what the person has selected in the level that they have open, with the nets that are only between these elements and those that lead to the rest",
      ),
    },
  },
  circuit_compare: {
    description:
      "With `version` it is an earlier state of this netlist; with `file` another netlist, and the person sees that in the schematic too. Without both: what the person has compared it with.",
    properties: {
      version: string(
        "An earlier version of this netlist, as circuit_history names it: the beginning of its id, or its name",
      ),
    },
    required: [],
  },
};

function toolsOf(circuit, folder) {
  const places = placesOf(circuit);
  const { find, wordsFor } = places;
  const fileName = (file) => {
    const way = path.relative(folder(), file);
    return way && !way.startsWith("..") ? way : file;
  };
  // The engine's answer. It throws an error of it, also the one of a tool
  async function ask(...question) {
    const answer = await circuit.ask(...question);
    if (answer.error || answer.isError) throw new Error(answer.error || answer.text);
    return answer;
  }
  const versions = changesOf({ circuit, ask, find, folder, fileName, cut });
  // Does a call name another netlist than the open one? Nothing of this window is about that
  const isOther = ({ netlist }) =>
    typeof netlist === "string" &&
    path.resolve(folder(), netlist.trim()) !== (circuit.state() || {}).deck;
  async function library(name, given) {
    const question = ["tool", name, JSON.stringify(given), folder()];
    const { text, isError, error } = isOther(given)
      ? await circuit.askOther(...question, "")
      : await circuit.ask(...question, circuit.state().level.path);
    if (error || isError) throw new Error(error || text);
    return text;
  }

  // What the agent is told when it begins
  async function list() {
    const { about, tools } = await circuit.tools();
    const all = tools.map(({ name, description, schema, ...one }) => {
      const { description: and, properties, required = schema.required } = MORE[name] || {};
      return {
        name,
        description: and ? `${description} ${and}` : description,
        schema: { ...schema, properties: { ...schema.properties, ...properties }, required },
        ...one,
      };
    });
    return { about: aboutOf(about), tools: [...all, ...OWN], prompts: PROMPTS };
  }

  // ------------------------------------------------------------- the answers

  // What the person has selected in the open level, as circuit_level tells a part of one: from the
  // element `first` on, or without it in short. undefined: nothing
  async function selected(first = "") {
    const {
      level: { path: at },
      selected: { parts, nets },
    } = circuit.state();
    return parts.length + nets.length
      ? (await ask("selected", first, folder(), at, ...parts, "", ...nets.map(({ net }) => net)))
          .text
      : undefined;
  }

  async function open({ file }) {
    const name = path.resolve(folder(), file);
    const was = circuit.state();
    await fs.promises.access(name, fs.constants.R_OK).catch(() => {
      throw new Error(`There is no file ${name} that can be read.`);
    });
    await circuit.open(name);
    const now = circuit.state();
    if (!now || (now.deck !== name && (!was || now.deck === was.deck))) {
      throw new Error(`${file} was not opened: the window tells why.`);
    }
    return library("circuit_overview", {});
  }

  async function show({ names: [first, ...others], inside, alone: isAlone = false }) {
    const found = await find(first);
    const all = [found];
    for (const other of others) all.push(await find(other, found.at));
    const away = all.find(({ at }) => at !== found.at);
    const cell = all.find(({ what }) => !what);
    const pick = (key) => all.flatMap(({ what }) => (what[key] === undefined ? [] : [what[key]]));
    if (others.length && cell) {
      throw new Error(
        `${sentence(wordsFor(cell))} is a level of its own: show it alone, or name devices and nets in it.`,
      );
    }
    if (away) {
      throw new Error(
        `${sentence(wordsFor(found))}, but ${wordsFor(away)}: the person sees one level at a time. Name only what is in one level.`,
      );
    }
    const one = others.length
      ? { at: found.at, what: { parts: pick("part"), nets: pick("net") } }
      : inside && found.level !== found.at
        ? { at: found.level }
        : found;
    const why = await circuit.show(one.at, one.what, { isAlone });
    if (why) throw new Error(why);
    return `The person now sees ${isAlone && one.what ? "only " : ""}${wordsFor(one)}.`;
  }

  const ANSWERS = {
    circuit_overview: async (given) =>
      [
        await library("circuit_overview", given),
        !isOther(given) &&
          versions.shown() &&
          `It is compared with ${versions.shown()} (circuit_compare)`,
      ]
        .filter(Boolean)
        .join("\n"),
    async circuit_level({ selected: isPart, ...given }) {
      if (isPart && isOther(given)) {
        throw new Error(
          "The person can only select something in the open netlist: leave out netlist, or selected.",
        );
      }
      const text = isPart
        ? await selected(given.first || 1)
        : await library("circuit_level", given);
      if (text === undefined) throw new Error("The person has selected nothing in the schematic.");
      return text;
    },
    async circuit_compare({ version, ...given }) {
      if (given.file === undefined && isOther(given)) {
        throw new Error(
          "Give the file of an older version of this netlist. The versions in circuit_history are those of the open one.",
        );
      }
      if (given.file === undefined) return versions.since({ version, ...given });
      if (version !== undefined) throw new Error("Give a file or a version, not both.");
      const text = await library("circuit_compare", given);
      // the person sees it, too
      if (!isOther(given)) circuit.compare(path.resolve(folder(), given.file));
      return text;
    },
    circuit_history: versions.history,
    circuit_show: show,
    circuit_open: open,
  };

  // (some models write null or an empty text for what they leave out. An empty `path` is the top
  // level)
  const isLeftOut = ([key, value]) =>
    value === null ||
    (["file", "netlist", "version", "name"].includes(key) && String(value).trim() === "");

  // The answer of a tool, `{ text, isError }`
  async function call(name, input) {
    const given = Object.fromEntries(Object.entries(input || {}).filter((one) => !isLeftOut(one)));
    if (name !== "circuit_open" && !circuit.state() && !isOther(given)) {
      return {
        text: "No netlist is open in the workbench. Open one with circuit_open if you know which, name its file in the argument netlist, or ask the person to open one.",
        isError: true,
      };
    }
    try {
      return { text: await (ANSWERS[name] ? ANSWERS[name](given) : library(name, given)) };
    } catch (e) {
      return { text: e.message, isError: true };
    }
  }

  // Where the person is, for the model. `cursor`: `{ file, line, text }` in the text of a netlist,
  // `from` and `to` if lines are selected there
  async function context(cursor) {
    const now = circuit.state();
    const lines = [];
    if (now) {
      const {
        deck,
        level: { path: at, cell },
        result,
      } = now;
      lines.push(
        `Netlist: ${deck}`,
        `Level that is open in the schematic: ${at ? `${at} (cell ${cell})` : levelName(at)}`,
        await selected().catch(() => undefined),
      );
      if (result) lines.push(`Operating point: ${result.file}`);
      if (versions.shown()) lines.push(`Compared with: ${versions.shown()}`);
      lines.push(...(await versions.news()));
    }
    if (cursor) {
      lines.push(
        `Cursor: ${cursor.file}:${cursor.line}${cursor.text.trim() ? `: ${cursor.text.trim().slice(0, 200)}` : " (an empty line)"}${cursor.from ? ` (selected: line ${cursor.from}${cursor.to > cursor.from ? ` to ${cursor.to}` : ""})` : ""}${cursor.isDirty ? " (the file has changes that are not saved)" : ""}`,
      );
    }
    return lines.filter((line) => line !== undefined).join("\n");
  }

  return { list, prompts: PROMPTS, places, call, context };
}

module.exports = { toolsOf };
