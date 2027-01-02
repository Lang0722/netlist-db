// What the agent asks this window, and the answers (harness/workbench.go is the other end): the
// tools for the circuit, the files as the editor has them, to write one, and to show a plot. So the
// person sees a change in the drawing and in the text, the history of the netlist has it with its
// reason (turns.js), and the agent hears what it has done to the checks.

function answersOf({ circuit, files, proposed, tools, turns, view }) {
  const before = new Map(); // what the checks said of a file before the agent wrote it: all of them
  const checks = async (file) =>
    files.isPart(file) ? circuit.ask("checks", "", "all") : undefined;

  // A file was written: what the agent should know then
  async function news(file) {
    const was = before.get(file);
    before.delete(file);
    proposed.written(file);
    const isPart = files.isPart(file);
    const [why] = await Promise.all([
      isPart ? circuit.read() : undefined,
      circuit.history.end(file),
    ]);
    if (!isPart) return "The netlist that is open does not use this file.";
    if (why) return `The netlist cannot be read now: ${why}`;
    const { text, isError } =
      was && !was.error ? await circuit.ask("news", files.folder(), JSON.stringify(was)) : {};
    return isError || !text ? "" : text;
  }
  // A file is about to be written, for this `reason`. `isOpen`: that is done in the editor
  // (`write`). Else the agent writes it itself, and says so (`changed`)
  async function begin({ path: file, reason }) {
    const isOpen = files.isEdited(file);
    before.set(file, await checks(file));
    await circuit.history.begin(file, turns.who(file, reason));
    return { isOpen };
  }
  // `done`: false: the file is not open here (any more). An agent of the person's own can ask this
  // alone
  async function write({ path: file, unified_diff: difference }) {
    const { isOpen } = before.has(file)
      ? { isOpen: files.isEdited(file) }
      : await begin({ path: file });
    if (!isOpen) return { done: false };
    const { note } = await circuit.cursor
      .quietly(() => files.edit(file, difference))
      .catch(async (e) => {
        await circuit.history.end(file);
        throw e;
      });
    if (note) await circuit.history.end(file, { isLate: true }); // (the person saves it)
    return { done: true, note: note || (await news(file)) };
  }

  const ANSWERS = {
    tools: tools.list,
    call: ({ name, arguments: given }) => view.keepKeys(() => tools.call(name, given)),
    context: async () => ({ text: await tools.context(files.cursor()) }),
    // (without a text it is the one on the disk)
    read: ({ path: file }) => ({ text: files.unsavedOf(file) }),
    // so the agent can read it without a question, wherever it is
    has: ({ path: file }) => ({ has: files.isPart(file) || files.hasTab(file) }),
    begin,
    write,
    changed: async ({ path: file }) => ({ note: await news(file) }),
    show: async ({ path: file }) => {
      await view.keepKeys(() => files.showPicture(file));
      return { shown: true };
    }, // (a plot, for the person)
  };
  // The answer to `{ ask, … }`; it throws why there is none
  return (question) => {
    if (!(question.ask in ANSWERS)) throw new Error(`there is no question ${question.ask}`);
    return ANSWERS[question.ask](question);
  };
}

module.exports = { answersOf };
