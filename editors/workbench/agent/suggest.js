// Completion in the text, at the key for it or while the person types (the setting `agent.complete`). complete.js has what the agent
// is asked, and the program that asks it.
const vscode = require("vscode");
const { warn } = require("./boxes");
const { Completer, spotOf } = require("./complete");
const { setting } = require("./setup");

const PAUSE = 600; // ms without a key, until the agent is asked while somebody types

function suggestOf({ circuit, setup }) {
  let environment, known, knownOf; // `known`: what the engine says, or will say, of the version `knownOf` of the netlist
  const completer = new Completer(() => { const [program, ...given] = setup.completer(); return [program, given, { env: environment, stdio: ["pipe", "pipe", "pipe"] }]; });

  function knownNow() {
    const now = circuit.state();
    if (now && knownOf !== now.version) [knownOf, known] = [now.version, factsOf()];
    return now && known;
  }
  async function factsOf() {
    const [ports, content, simulation] = await Promise.all([circuit.ask("ports"), circuit.ask("content", ""), circuit.ask("simulation")]);
    return ports.error ? undefined : { ports, models: (content.rows || []).filter((row) => row.model), params: simulation.params || [] };
  }
  async function provideInlineCompletionItems(document, position, { triggerKind }, token) {
    const isAsked = triggerKind === vscode.InlineCompletionTriggerKind.Invoke, when = setting("complete");
    if (when === "off" || (!isAsked && when !== "typing")) return undefined;
    if (setup.isOwn()) return void (isAsked && vscode.window.setStatusBarMessage("Your own agent (agent.command) does not complete at the cursor. “Write Here with the Agent” asks it", 6000));
    if (!isAsked) {
      const { text } = document.lineAt(position.line);
      if (text.slice(position.character).trim() || /^\s*\*/.test(text) || !(await setup.hasKey())) return undefined;
      await new Promise((done) => setTimeout(done, PAUSE));
      if (token.isCancellationRequested) return undefined;
    }
    environment = await setup.agentEnvironment();
    const spot = spotOf(document.getText(), document.offsetAt(position), await knownNow());
    if (token.isCancellationRequested) return undefined;
    const answer = completer.ask(spot, (stop) => token.onCancellationRequested(stop));
    if (isAsked) vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: "$(sparkle) The agent completes the netlist" }, () => answer);
    const { text, error } = await answer;
    if (error && isAsked && !token.isCancellationRequested) refuse(error);
    else if (isAsked && !text && !token.isCancellationRequested) vscode.window.setStatusBarMessage("The agent has nothing for this place. “Write Here with the Agent” can ask you what is missing", 6000);
    return text ? [new vscode.InlineCompletionItem(text, new vscode.Range(position, position))] : undefined;
  }
  async function refuse(error) {
    if (!error.includes("Set the Key for Claude")) return void warn(`The netlist was not completed: ${error}`);
    if (await warn("The agent has no key for Claude that works, so it cannot complete the netlist.", "Set the Key")) vscode.commands.executeCommand("agent.setKey");
  }
  return { provideInlineCompletionItems, dispose: () => completer.dispose() }; // (the next question starts the program anew, with the settings of then)
}

module.exports = { suggestOf };
