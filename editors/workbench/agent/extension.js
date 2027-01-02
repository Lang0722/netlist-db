// An agent beside the circuit: it explains the netlist that is open, and writes in it. This file
// only puts its parts together:
//
//     conversation.js   the conversation, with the programs behind it (talk.js, harness/), and what
//                       the terminal shows of its edits (edits.js, change.js)
//     turns.js          what it does for one question: the history of the netlist has each change
//                       with that, and shows all of them in one go
//     view.js           the page in the window: a terminal (media/page.js) that has the
//                       conversation (screen.js)
//     answers.js        what the agent asks this window: about the circuit (tools.js, changes.js),
//                       and to write a file (files.js)
//     about.js          what the model is told of this window, and the commands with a slash
//     places.js         which element, net or level a name means
//     proposed.js       a change that it proposes: in the drawing, and in the text (texts.js,
//                       change.js), until the person has said yes or no
//     commands.js       what the person asks the agent for
//     links.js          where the names in an answer lead (names.js)
//     suggest.js        completion in the text (complete.js)
//     setup.js          the settings, the programs, and the way to the model
//     connect.js        asks the person for that way
//     boxes.js, lines.js: the messages, and how the parts and programs speak to each other
//
// The circuit plugin answers all questions about the netlist, and knows nothing of this one. What
// the agent can ask about any netlist is defined in the library (src/agent): it is the same for
// other agents, which ask the program netlist-mcp.
const vscode = require("vscode");
const { answersOf } = require("./answers");
const { warn } = require("./boxes");
const { commandsOf } = require("./commands");
const { conversationOf } = require("./conversation");
const { NETLIST, filesOf } = require("./files");
const { answerAt } = require("./lines");
const { linksOf } = require("./links");
const { namesOf } = require("./names");
const { proposedOf } = require("./proposed");
const { setupOf } = require("./setup");
const { suggestOf } = require("./suggest");
const { textsOf } = require("./texts");
const { toolsOf } = require("./tools");
const { turnsOf } = require("./turns");
const { viewOf } = require("./view");

async function activate(context) {
  const { exports: circuit } = vscode.extensions.getExtension("netlist-db.circuit");
  const view = viewOf({ circuit, media: vscode.Uri.joinPath(context.extensionUri, "media") });
  const files = filesOf(circuit);
  const tools = toolsOf(circuit, files.folder);
  const names = namesOf(circuit, tools.places);
  const texts = textsOf({ circuit, files });
  const proposed = proposedOf({ circuit, files, texts, view });
  const turns = turnsOf({ circuit, files, view });
  const setup = setupOf({ context, files, view });
  const suggest = suggestOf({ circuit, setup });
  const isServed = answerAt(
    setup.socket,
    answersOf({ circuit, files, proposed, tools, turns, view }),
  ).then(
    (one) => context.subscriptions.push(one),
    (e) => warn(`The agent cannot ask about the circuit: ${e.message}`),
  );
  const conversation = conversationOf({ files, names, proposed, setup, turns, view, isServed });
  const links = linksOf({ circuit, files, names, view });

  // What runs goes on with other settings. `model`: with this one, that the person has just chosen
  async function renew(model) {
    suggest.dispose();
    setup.notice();
    await conversation.renew(model);
  }
  const commands = commandsOf({ circuit, conversation, files, setup, tools, view, renew });
  view.hears({
    ready({ size }) {
      view.ready();
      setup.notice();
      conversation.onPage(size);
    },
    size: ({ size }) => conversation.resize(size),
    input({ text }) {
      view.isTyping();
      conversation.type(text);
    },
    again: conversation.anew,
    act: commands.act,
    open: links.open,
    glance: links.glance,
    names: async ({ id, words, text }) =>
      view.tell("names", { id, titles: await links.titles(words, text) }),
  });

  context.subscriptions.push(
    {
      dispose() {
        conversation.dispose();
        suggest.dispose();
        setup.dispose();
      },
    },
    texts.provider,
    ...Object.entries(commands.all).map(([name, act]) =>
      vscode.commands.registerCommand(`agent.${name}`, act),
    ),
    vscode.window.registerWebviewViewProvider("agent.page", view.provider, {
      webviewOptions: { retainContextWhenHidden: true },
    }),
    vscode.languages.registerInlineCompletionItemProvider(NETLIST, suggest),
    vscode.languages.registerCodeActionsProvider(NETLIST, commands.corrections, {
      providedCodeActionKinds: [vscode.CodeActionKind.QuickFix],
    }),
    ...commands.offers.map(circuit.offer),
    circuit.onDidMove(view.place),
    vscode.workspace.onDidGrantWorkspaceTrust(conversation.renewWhenDone),
    vscode.workspace.onDidChangeConfiguration((e) => {
      const isOf = (name) => e.affectsConfiguration(name);
      if (setup.isKeeping) return; // (there is more to come: commands.js goes on then)
      if (isOf("agent.baseUrl") || isOf("http.proxy") || (isOf("agent") && !conversation.hasSaid)) {
        return renew();
      } // (the way to the model: without the new one the conversation could not go on)
      if (isOf("agent")) {
        suggest.dispose();
        setup.notice();
      }
    }),
  );
}

module.exports = { activate };
