// What the agent asks this window, and the answers (harness/workbench.go is the other end): the tools for the circuit, the files as
// the editor has them, and to write one. So the person sees a change in the drawing and in the text, and the agent hears what it
// has done to the checks.
const { newsOf } = require("./tools");

function answersOf({ circuit, files, texts, tools, view }) {
  const before = new Map(); // what the checks said of a file before the agent wrote it
  const checks = async (file) => (files.isPart(file) ? circuit.ask("checks") : undefined);

  // A file was written: what the agent should know then
  async function news(file) {
    const was = before.get(file);
    before.delete(file);
    texts.written(file);
    view.face.written();
    if (!files.isPart(file)) return "The netlist that is open does not use this file.";
    const why = await circuit.read();
    if (why) return `The netlist cannot be read now: ${why}`;
    const now = await circuit.ask("checks");
    return was && !was.error && !now.error ? newsOf(was, now) : "";
  }
  // `done`: false: the file is not open here, so the agent writes it itself, and says so with `changed`
  async function write({ path: file, text }) {
    await view.face.seen(file);
    before.set(file, await checks(file));
    const one = await files.edit(file, text);
    return one ? { done: true, note: one.note || (await news(file)) } : { done: false };
  }

  const ANSWERS = {
    tools: () => ({ about: tools.about, tools: tools.tools, prompts: tools.prompts }),
    call: ({ name, arguments: given }) => view.keepKeys(() => tools.call(name, given)),
    context: () => ({ text: tools.context(files.cursor()) }),
    read({ path: file }) { const document = files.documentOf(file); return document ? { text: document.getText() } : {}; },
    has: ({ path: file }) => ({ has: files.isPart(file) || files.hasTab(file) }), // so the agent can read it without a question, wherever it is
    write, changed: async ({ path: file }) => ({ note: await news(file) }),
  };
  // The answer to `{ ask, … }`; it throws why there is none
  return (question) => {
    if (!(question.ask in ANSWERS)) throw new Error(`there is no question ${question.ask}`);
    return ANSWERS[question.ask](question);
  };
}

module.exports = { answersOf };
