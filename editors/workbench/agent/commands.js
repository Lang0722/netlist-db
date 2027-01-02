// What the person asks the agent for: with the commands of the menu and of the right click, with
// the buttons on the page, and for a message of the checks in the text. Most of it is about a
// place: in the drawing, in the lists, or in the text.
const vscode = require("vscode");
const path = require("path");
const { fail, inform, warn } = require("./boxes");
const { connect } = require("./connect");
const { NETLIST } = require("./files");

// in place of what a menu gives a command: it is about what is selected in the drawing
const DRAWING = {};
const join = (above, name) => (above ? `${above}.${name}` : name);
const openNetlist = () => vscode.commands.executeCommand("circuit.openNetlist");
const settings = () =>
  vscode.commands.executeCommand("workbench.action.openSettings", "@ext:netlist-db.circuit-agent");

// `renew(model)`: what runs goes on with another way to the model, and with this one if it is given
function commandsOf({ circuit, conversation, files, setup, tools, view, renew }) {
  // A message that a command makes. `sent`: the same for an agent that does not know our commands
  function say(text, sent) {
    conversation.speak(text, setup.isOwn() ? sent : text);
    return view.focus();
  }
  const promptOf = (name, rest) =>
    `${tools.prompts.find((one) => one.name === name).text}${rest ? `\n\n${rest}` : ""}`;
  const run = (name, rest = "") => say(`/${name}${rest ? ` ${rest}` : ""}`, promptOf(name, rest));

  // Several things of a level, as the person says it. (The agent is told all of them: `context` in
  // tools.js)
  const several = (at, names) =>
    `${circuit.library().Words.names(names, 12)} in ${at || "the top level"}`;
  // What a command is about: a row of the lists, a place in a text (its uri), or what is selected
  // in the drawing. Without `given` it is where the person is. As a name that the agent knows; "":
  // nothing is meant
  async function subject(given) {
    if (given && (given.path !== undefined || given.first !== undefined) && !given.scheme) {
      return given.path ?? (given.copies === 0 ? given.first : given.cell);
    }
    const { text } = circuit.cursor;
    const editor = given
      ? given.scheme && vscode.window.activeTextEditor
      : text && text.document.languageId === NETLIST.language && text;
    if (editor) return subjectIn(editor);
    const now = circuit.state();
    if (!now) return "";
    const {
      level: { path: at },
      selected: { parts, nets },
    } = now;
    if (parts.length + nets.length > 1) {
      return several(at, [...parts, ...nets.map(({ net }) => net)]);
    }
    return parts.length ? join(at, parts[0]) : nets.length ? nets[0].full : at;
  }
  async function subjectIn(editor) {
    const { file, line, from, to } = files.placeIn(editor);
    const short = files.shortOf(file);
    if (to > from && editor.selections.length < 2) return `${short}:${from} to ${to}`;
    const found = files.isPart(file) && (await circuit.placeOf(editor));
    if (!found) return `${short}:${line}`;
    const { at, what } = found;
    if (what) return what.parts ? several(at, what.parts) : join(at, what.part);
    const { cell } = await circuit.ask("children", at);
    return cell || at;
  }
  async function explain(given) {
    const name = await subject(given);
    if (!name && !circuit.state()) {
      return vscode.window
        .showInformationMessage(
          "Open a netlist first: the agent explains what you select in it.",
          "Open a Netlist",
        )
        .then((isWanted) => isWanted && openNetlist());
    }
    return run("explain", name || "the whole netlist");
  }
  const checks = () => run("checks");
  const testbench = async (given) => run("testbench", await subject(given));
  // Writes the name of what is meant into the message: the person goes on with the question
  async function ask(given) {
    const now = circuit.state();
    const name = (await subject(given)) || (now && path.basename(now.deck));
    if (name) conversation.write(`${name} `);
    await view.focus();
  }
  async function writeHere() {
    const now = files.cursor();
    if (!now) {
      return void inform("Put the cursor in the text of the netlist where something is missing.");
    }
    const at = `${files.shortOf(now.file)}:${now.line}`;
    const text = await vscode.window.showInputBox({
      title: `What Is Missing at ${path.basename(now.file)}:${now.line}?`,
      prompt:
        "The agent writes it, and shows you the change first. Leave it empty if the text says it already.",
      placeHolder: "for example: a cascode for the mirror above, same sizes",
    });
    if (text !== undefined) return run("complete", `${at}${text.trim() ? ` ${text.trim()}` : ""}`);
  }

  // A message of the checks can be given to the agent, where the other corrections are
  function correct(file, line, message) {
    const text = `Look at ${files.shortOf(file)}:${line} and tell me what is wrong there and how to correct it: ${message}`;
    return say(text, text);
  }
  const corrections = {
    provideCodeActions: (document, range, { diagnostics }) =>
      diagnostics.slice(0, 3).map((one) => {
        const action = new vscode.CodeAction(
          `Ask the agent: ${one.message.split("\n")[0].slice(0, 80)}`,
          vscode.CodeActionKind.QuickFix,
        );
        action.diagnostics = [one];
        action.command = {
          command: "agent.correct",
          title: action.title,
          arguments: [document.uri.fsPath, one.range.start.line + 1, one.message],
        };
        return action;
      }),
  };

  async function connectModel() {
    if (setup.isOwn()) {
      return void warn(
        "Your own agent answers here (agent.command): it has settings of its own for its model.",
      );
    }
    try {
      const made = await connect(setup);
      if (!made) return;
      await renew(made.model);
      inform(`${made.model || "The model"} at ${made.server} answers from now on.`);
    } catch (e) {
      fail(
        `This could not be kept: ${e.message}. You can also start the program with OPENAI_BASE_URL and OPENAI_API_KEY set.`,
      );
    }
  }
  async function removeKey() {
    const server = await setup.dropKey();
    if (!server) return void inform("The agent has kept no key for this server.");
    await renew();
    inform(`The key for ${server} is removed.`);
  }
  // The same tools for an agent that runs elsewhere
  async function share() {
    const text = JSON.stringify(
      {
        mcpServers: {
          "circuit-workbench": { command: setup.programs.agent, args: ["mcp"] },
          ...(setup.parser && { spice: { command: setup.parser } }),
        },
      },
      null,
      2,
    );
    if (
      await vscode.window.showInformationMessage(
        `Another agent can ask this window about the circuit, too${setup.parser ? ", and read the results of simulations" : ""}: over MCP, the protocol for tools of agents. While no window is open, the same tools read the files. Most agents take this in their settings:`,
        { modal: true, detail: text },
        "Copy It",
      )
    ) {
      vscode.env.clipboard.writeText(text);
    }
  }
  function showPlace() {
    const now = circuit.state();
    if (!now) return openNetlist();
    const {
      level,
      selected: { parts, nets },
    } = now;
    return circuit.show(level.path, { parts, nets: nets.map(({ net }) => net) });
  }

  const onPage = (act) => async () => {
    await view.focus();
    await act();
  };
  const earlier = () => conversation.begin("");
  const ACTS = {
    // the buttons on the page
    place: showPlace,
    openNetlist,
    example: () => vscode.commands.executeCommand("circuit.example"),
    explain: () => explain(DRAWING),
    checks,
    testbench: () => testbench(DRAWING),
    stop: conversation.stop,
    connect: connectModel,
    settings,
    again: conversation.anew,
    earlier,
  };
  return {
    run,
    corrections,
    act: ({ act }) => act in ACTS && ACTS[act](),
    // for the right click in the drawing
    offers: [
      { title: "Ask the Agent About It …", key: "Ctrl+I", run: () => ask(DRAWING) },
      { title: "Explain It with the Agent", key: "Ctrl+F9", run: () => explain(DRAWING) },
      { title: "Ask", isButton: true, run: () => view.turn() },
    ],
    // `agent.` is in front of these names in package.json
    all: {
      open: view.focus,
      explain,
      ask,
      checks,
      testbench,
      writeHere,
      correct,
      connect: connectModel,
      removeKey,
      settings,
      share,
      stop: conversation.stop,
      complete: () => vscode.commands.executeCommand("editor.action.inlineSuggest.trigger"),
      new: onPage(() => (!conversation.isThere || conversation.hasSaid) && conversation.anew()),
      earlier: onPage(earlier),
    },
  };
}

module.exports = { commandsOf };
