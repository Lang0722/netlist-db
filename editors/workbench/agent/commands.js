// What the person asks the agent for: with the commands of the menu and of the right click, with the buttons on the page, and for a
// message of the checks in the text. Most of it is about a place: in the drawing, in the lists, or in the text.
const vscode = require("vscode");
const path = require("path");
const { inform } = require("./boxes");
const { NETLIST } = require("./files");

const join = (above, name) => (above ? `${above}.${name}` : name);
const openNetlist = () => vscode.commands.executeCommand("circuit.openNetlist");
const settings = () => vscode.commands.executeCommand("workbench.action.openSettings", "@ext:netlist-db.circuit-agent");

// `renew()`: what runs goes on with another key
function commandsOf({ circuit, cites, conversation, files, setup, tools, view, renew }) {
  // A message that a command makes. `sent`: the same for an agent that does not know our commands; `name`: what it is about
  async function say(text, sent, name) {
    const note = name ? await view.face.noteOf(name) : "";
    conversation.speak(text + note, (setup.isOwn() ? sent : text) + note);
    await view.focus();
  }
  const promptOf = (name, rest) => `${tools.prompts.find((one) => one.name === name).text}${rest ? `\n\n${rest}` : ""}`;
  // `about`: the name in `rest` that it is about
  const run = (name, rest = "", about = rest) => say(`/${name}${rest ? ` ${rest}` : ""}`, promptOf(name, rest), about);

  // What a command is about: a row of the lists, a place in a text (its uri), or what is selected in the drawing. As a name that
  // the agent knows; "": nothing is meant
  async function subject(given) {
    if (given && (given.path !== undefined || given.first !== undefined) && !given.scheme) return given.path ?? (given.copies === 0 ? given.first : given.cell);
    const editor = vscode.window.activeTextEditor, isInText = given ? given.scheme : editor && NETLIST.language === editor.document.languageId;
    if (isInText && editor) {
      const { file, line, from, to } = files.cursor(), short = files.shortOf(file);
      if (from !== undefined && to > from) return `${short}:${from} to ${to}`;
      const found = files.isPart(file) && (await circuit.placeOf(editor.document, line - 1));
      if (!found) return `${short}:${line}`;
      if (found.what) return join(found.at, found.what.part);
      const { cell } = await circuit.ask("children", found.at);
      return cell || found.at;
    }
    const now = circuit.state();
    if (!now) return "";
    const { level, selected } = now;
    return selected ? (selected.part !== undefined ? join(level.path, selected.part) : selected.full || selected.net) : level.path;
  }
  async function explain(given) {
    const name = await subject(given);
    if (!name && !circuit.state()) return vscode.window.showInformationMessage("Open a netlist first: the agent explains what you select in it.", "Open a Netlist").then((isWanted) => isWanted && openNetlist());
    return run("explain", name || view.face.whole());
  }
  const checks = () => run("checks"), testbench = async (given) => run("testbench", await subject(given));
  // Puts what is meant into the message on the page, for a question about it
  async function ask(given) {
    const one = await cites.named(await subject(given));
    await view.focus();
    if (one) view.face.cite(one);
  }
  async function writeHere() {
    const now = files.cursor();
    if (!now) return void inform("Put the cursor in the text of the netlist where something is missing.");
    const at = `${files.shortOf(now.file)}:${now.line}`;
    const text = await vscode.window.showInputBox({ title: `What Is Missing at ${path.basename(now.file)}:${now.line}?`, prompt: "The agent writes it, and shows you the change first. Leave it empty if the text says it already.", placeHolder: "for example: a cascode for the mirror above, same sizes" });
    if (text !== undefined) return run("complete", `${at}${text.trim() ? ` ${text.trim()}` : ""}`, at);
  }

  // A message of the checks can be given to the agent, where the other corrections are
  function correct(file, line, message) {
    const at = `${files.shortOf(file)}:${line}`, text = `Look at ${at} and tell me what is wrong there and how to correct it: ${message}`;
    return say(text, text, at);
  }
  const corrections = {
    provideCodeActions: (document, range, { diagnostics }) => diagnostics.slice(0, 3).map((one) => {
      const action = new vscode.CodeAction(`Ask the agent: ${one.message.split("\n")[0].slice(0, 80)}`, vscode.CodeActionKind.QuickFix);
      action.diagnostics = [one];
      action.command = { command: "agent.correct", title: action.title, arguments: [document.uri.fsPath, one.range.start.line + 1, one.message] };
      return action;
    }),
  };

  async function setKey() {
    if (!(await setup.askKey())) return;
    await renew();
    inform("The agent has its key now.");
  }
  async function removeKey() {
    await setup.dropKey();
    await renew();
    inform("The key of the agent is removed.");
  }
  // The same tools for an agent in a terminal
  async function connect() {
    const { agent } = setup.programs, line = `claude mcp add circuit-workbench -- ${/^[\w./-]+$/.test(agent) ? agent : `'${agent.replace(/'/g, "'\\''")}'`} mcp`;
    if (await vscode.window.showInformationMessage("Another agent can ask this window about the circuit, too: over MCP, the protocol for tools of agents. For Claude Code type this once in a terminal:", { modal: true, detail: line }, "Copy It")) vscode.env.clipboard.writeText(line);
  }
  function showPlace() {
    const now = circuit.state();
    if (!now) return openNetlist();
    const { level, selected } = now;
    return circuit.show(level.path, selected && (selected.part ? { part: selected.part } : { net: selected.net }));
  }

  const onPage = (act) => async () => { await view.focus(); await act(); }, choose = (name) => onPage(() => view.face.ask({ type: "slash_command", name }));
  const ACTS = { // the buttons on the page
    place: showPlace, openNetlist, example: () => vscode.commands.executeCommand("circuit.example"),
    explain: () => explain(), checks, testbench: () => testbench(), stop: conversation.stop,
    key: setKey, settings, again: conversation.anew, earlier: () => view.face.earlier(),
  };
  return {
    run, corrections,
    act: ({ act }) => act in ACTS && ACTS[act](),
    // `agent.` is in front of these names in package.json
    all: {
      open: view.focus, explain, ask, checks, testbench, writeHere, correct, setKey, removeKey, settings, connect, stop: conversation.stop,
      complete: () => vscode.commands.executeCommand("editor.action.inlineSuggest.trigger"),
      new: onPage(() => (!conversation.now || conversation.hasSaid) && conversation.anew()), earlier: onPage(() => view.face.earlier()),
      chooseModel: choose("model"), chooseApproval: choose("approvals"),
    },
  };
}

module.exports = { commandsOf };
