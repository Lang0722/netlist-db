// Completion in the text, at the key for it or while the person types (the setting
// `agent.complete`). complete.js has what the agent is asked, and the program that asks it.
const vscode = require("vscode");
const { isDeepStrictEqual } = require("util");
const { inform, warn } = require("./boxes");
const { Completer, spotOf } = require("./complete");
const { namesUs, setting } = require("./setup");

const PAUSE = 600; // ms without a key, until the agent is asked while somebody types

function suggestOf({ circuit, setup }) {
  let environment;
  let known;
  // `known`: what the engine says, or will say, of the version `knownOf` of the netlist
  let knownOf;
  const completer = new Completer(() => {
    const [program, ...given] = setup.completer();
    return [program, given, { env: environment, stdio: ["pipe", "pipe", "pipe"] }];
  });

  function knownNow() {
    const now = circuit.state();
    if (now && knownOf !== now.version) [knownOf, known] = [now.version, factsOf()];
    return now && known;
  }
  async function factsOf() {
    const [ports, content, simulation] = await Promise.all([
      circuit.ask("ports"),
      circuit.ask("content", ""),
      circuit.ask("simulation"),
    ]);
    return ports.error
      ? undefined
      : {
          ports,
          models: (content.rows || []).filter((row) => row.model),
          params: simulation.params || [],
        };
  }
  async function provideInlineCompletionItems(document, position, { triggerKind }, token) {
    const isAsked = triggerKind === vscode.InlineCompletionTriggerKind.Invoke;
    const when = setting("complete");
    if (when === "off" || (!isAsked && when !== "typing")) return undefined;
    if (setup.isOwn()) {
      return void (
        isAsked &&
        inform(
          "Your own agent (agent.command) does not complete at the cursor. “Write Here with the Agent” asks it",
        )
      );
    }
    if (!isAsked) {
      const { text } = document.lineAt(position.line);
      if (text.slice(position.character).trim() || /^\s*\*/.test(text) || !setup.isConnected()) {
        return undefined;
      }
      await new Promise((done) => setTimeout(done, PAUSE));
      if (token.isCancellationRequested) return undefined;
    }
    const now = await setup.agentEnvironment();
    // (what runs asks another server, or with another key)
    if (!isDeepStrictEqual(now, environment)) completer.dispose();
    environment = now;
    const spot = spotOf(document.getText(), document.offsetAt(position), await knownNow());
    if (token.isCancellationRequested) return undefined;
    const answer = completer.ask(spot, (stop) => token.onCancellationRequested(stop));
    if (isAsked) {
      vscode.window.withProgress(
        {
          location: vscode.ProgressLocation.Notification,
          title: "The agent completes the netlist",
        },
        () => answer,
      );
    }
    const { text, error } = await answer;
    if (error && isAsked && !token.isCancellationRequested) refuse(error);
    else if (isAsked && !text && !token.isCancellationRequested) {
      inform(
        "The agent has nothing for this place. “Write Here with the Agent” can ask you what is missing",
      );
    }
    return text
      ? [new vscode.InlineCompletionItem(text, new vscode.Range(position, position))]
      : undefined;
  }
  async function refuse(error) {
    const way = "Connect a Model";
    if (
      (await warn(`The netlist was not completed: ${error}`, ...(namesUs(error) ? [way] : []))) ===
      way
    ) {
      vscode.commands.executeCommand("agent.connect");
    }
  }
  // (the next question starts the program anew, with the settings of then)
  return { provideInlineCompletionItems, dispose: () => completer.dispose() };
}

module.exports = { suggestOf };
