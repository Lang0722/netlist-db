// An agent beside the circuit: it explains the netlist that is open, and writes in it. This file only puts its parts together:
//
//     conversation.js   the conversation, with the programs behind it (talk.js, harness/)
//     view.js           the page in the window. face.js has what chat.js and terminal.js, the two that it can be, have in common
//     answers.js        what the agent asks this window: about the circuit (tools.js), and to write a file (files.js, texts.js)
//     commands.js       what the person asks the agent for
//     links.js          where the names in an answer lead (names.js, cite.js)
//     suggest.js        completion in the text (complete.js)
//     setup.js          the settings, the key and the programs
//
// The circuit plugin answers all questions about the netlist, and knows nothing of this one.
const vscode = require("vscode");
const { answersOf } = require("./answers");
const { warn } = require("./boxes");
const { chatOf } = require("./chat");
const { citesOf } = require("./cite");
const { commandsOf } = require("./commands");
const { conversationOf } = require("./conversation");
const { NETLIST, filesOf } = require("./files");
const { answerAt } = require("./lines");
const { linksOf } = require("./links");
const { namesOf } = require("./names");
const { setting, setupOf } = require("./setup");
const { suggestOf } = require("./suggest");
const { terminalOf } = require("./terminal");
const { textsOf } = require("./texts");
const { toolsOf } = require("./tools");
const { viewOf } = require("./view");

async function activate(context) {
  const { exports: circuit, extensionUri } = vscode.extensions.getExtension("netlist-db.circuit"), mediaOf = (uri) => vscode.Uri.joinPath(uri, "media");
  const files = filesOf(circuit), tools = toolsOf(circuit, files.folder), names = namesOf(circuit, tools), cites = citesOf(circuit, tools), texts = textsOf({ circuit, files });
  const view = viewOf({ circuit, media: mediaOf(context.extensionUri), shared: mediaOf(extensionUri) }), setup = setupOf({ context, files, view }), suggest = suggestOf({ circuit, setup });
  const isServed = answerAt(setup.socket, answersOf({ circuit, files, texts, tools, view })).then((one) => context.subscriptions.push(one), (e) => warn(`The agent cannot ask about the circuit: ${e.message}`));
  const conversation = conversationOf({ files, names, setup, texts, view, isServed }), links = linksOf({ circuit, cites, files, names, view });

  // What runs goes on with other settings, or with another key
  async function renew() {
    suggest.dispose();
    setup.notice();
    await conversation.renew();
  }
  const commands = commandsOf({ circuit, cites, conversation, files, setup, tools, view, renew });

  const parts = {
    circuit, cites, commands, conversation, files, links, setup, texts, tools, view, version: vscode.version, readClipboard: () => vscode.env.clipboard.readText(),
    note: (text) => vscode.window.setStatusBarMessage(text, 5000),
    pageIsReady() {
      view.ready();
      view.place();
      setup.notice();
    },
  };
  const faces = { chat: chatOf(parts), terminal: terminalOf(parts) }, wantedFace = () => (setting("page") === "terminal" ? faces.terminal : faces.chat);
  view.turnTo(wantedFace());

  context.subscriptions.push(
    { dispose() { conversation.dispose(); suggest.dispose(); setup.dispose(); } }, files.watcher, texts.provider,
    ...Object.entries(commands.all).map(([name, act]) => vscode.commands.registerCommand(`agent.${name}`, act)),
    vscode.window.registerWebviewViewProvider("agent.page", view.provider, { webviewOptions: { retainContextWhenHidden: true } }),
    vscode.languages.registerInlineCompletionItemProvider(NETLIST, suggest),
    vscode.languages.registerCodeActionsProvider(NETLIST, commands.corrections, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix] }),
    circuit.offer({ title: "Ask the Agent About It …", key: "Ctrl+I", run: () => commands.all.ask() }), circuit.offer({ title: "Explain It with the Agent", key: "Ctrl+F9", run: () => commands.all.explain() }),
    circuit.onDidMove(view.place),
    vscode.workspace.onDidGrantWorkspaceTrust(conversation.renewWhenDone),
    vscode.workspace.onDidChangeConfiguration((e) => {
      const isOf = (name) => e.affectsConfiguration(name), face = wantedFace();
      if (isOf("agent.page")) return face !== view.face && conversation.turnTo(face);
      if (isOf("agent.baseUrl") || isOf("http.proxy") || (isOf("agent") && !conversation.hasSaid)) return renew(); // (the way to Claude: without the new one the conversation could not go on)
      if (isOf("agent")) { suggest.dispose(); setup.notice(); }
    }));
}

module.exports = { activate };
