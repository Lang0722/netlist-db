// A change that the agent proposes, until the person has said yes or no to it: the drawing has it in place of the netlist, before it is written
// (`propose` of the circuit plugin), and the text has it beside what is there now (texts.js). The question itself is in the terminal.
const LATEST = 1500; // ms that the text waits for the drawing
const wait = (ms) => new Promise((done) => setTimeout(done, ms));

function proposedOf({ circuit, files: { fullOf }, texts }) {
  const answers = new Map(); // the changes that were asked about in this turn, by the ids of the questions: undefined, or whether it is wanted

  // The new texts, `{ file: text }`; undefined: they do not fit what is in the files now
  async function newTexts(changes) {
    const all = await Promise.all(Object.entries(changes).map(async ([name, change]) => [fullOf(name), await texts.newText(change, fullOf(name))]));
    return all.every(([, text]) => text !== undefined) ? Object.fromEntries(all) : undefined;
  }

  return {
    // The question of the agent. `exact`: the changes as they are, if the terminal shows them in another way (with names for characters
    // that nobody sees). `decide(isWanted)`: the person has answered it in the drawing
    async asked({ call_id: id, changes: shown, exact: changes = shown }, decide) {
      const showText = () => texts.show(id, changes).catch(() => {}), isOpen = () => answers.has(id) && answers.get(id) === undefined;
      answers.set(id, undefined);
      const drawn = circuit.propose({ id, texts: () => newTexts(changes), decide, showText, hideText: () => texts.hide(id) }).catch(() => {}).then(() => isOpen() || circuit.endProposal(id, answers.get(id))); // (it was answered meanwhile)
      await Promise.race([drawn, wait(LATEST)]); // (the text goes below the drawing: so that has to be there first)
      if (isOpen()) showText();
    },
    answered(id, isWanted) {
      if (!answers.has(id)) return;
      answers.set(id, isWanted);
      texts.answered(id, isWanted);
      circuit.endProposal(id, isWanted); // (one that is wanted stays until the netlist has it)
    },
    // The agent has written a file: it can be the new netlist
    written(file) {
      texts.written(file);
      circuit.openDraft(false);
    },
    // The turn has ended: so nothing is written any more, and a new netlist is opened
    async end() {
      const ids = [...answers.keys()];
      answers.clear();
      texts.end();
      await circuit.openDraft(true);
      for (const id of ids) circuit.endProposal(id);
    },
  };
}

module.exports = { proposedOf };
