// An earlier version of the netlist (history.js), as it was then: its drawing in place of that of
// the netlist, with what was different from the version before; its text beside the text of that
// one; and the name that the person gives it. What the agent has done for one question can be
// several versions: then `was` is the one before all of them.
const vscode = require("vscode");
const path = require("path");
const { fail, warn } = require("./boxes");
const { homeOf } = require("./drawing");
const { nameOf, stepsOf } = require("./history");
const Words = require("./media/words");

// of the texts: the address has the file, and behind it which version of which netlist
const SCHEME = "circuit-version";
const LARGE = 50 * 2 ** 20; // bytes: VS Code does not compare larger texts
const whenOf = ({ name, time }) => (name ? `“${name}”` : Words.moment(time));

function pastOf({
  context,
  now,
  view,
  cursor,
  editors,
  history,
  comparison,
  proposals,
  tellChanges,
}) {
  // the version that is on its way: `{ id, was, isAgainst: as in `compare`, engine: what reads it
  // }`. What was asked for last counts
  let reading;
  // A version, its place in all of them, and the one before it that can be read
  async function find(id, was) {
    const of = history.open;
    const all = of ? await history.list() : [];
    const k = all.findIndex((one) => one.id === id);
    const from = Math.max(k, was ? all.findIndex((one) => one.id === was) - 1 : k);
    return {
      of,
      all,
      k,
      one: all[k],
      steps: stepsOf(all.slice(k, from + 1)),
      base: all[from + 1],
      before: all.slice(from + 1).find(({ isBroken }) => !isBroken),
    };
  }

  // Draws it in place of the netlist. The newest one is what the netlist is now: so it only marks
  // what is different in that
  const show = (id, was) => begin({ id, was, isAgainst: false }, draw);
  // What has changed since then
  const compare = (id, was) => begin({ id, was, isAgainst: true }, drawAgainst);
  async function begin(own, act) {
    // (somebody has clicked twice)
    if (reading && ["id", "was", "isAgainst"].every((key) => reading[key] === own[key])) return;
    forget();
    reading = own;
    await act(own, () => own === reading).finally(() => {
      if (own === reading) reading = undefined;
    });
  }
  // Nobody wants to see that one any more, and a large netlist takes some seconds, and much memory
  function forget() {
    if (reading && reading.engine) reading.engine.dispose();
    reading = undefined;
  }
  async function draw(own, isStill) {
    const { id, was } = own;
    const { of, k, one, steps, before } = await find(id, was);
    if (!one || !isStill()) return undefined;
    if (one.isBroken) return showText({ id, was });
    if (!k) {
      return before
        ? showNewest(before.id, { id, was }, isStill)
        : now.draft
          ? proposals.end(now.draft.id)
          : view.tell({
              type: "say",
              text: "The netlist is like that now, and there is no earlier version to compare it with",
            });
    }
    view.open();
    view.tell({ type: "say", text: `Reading the version of ${Words.moment(one.time)} …` });
    const engine = await view
      .working("Reading an earlier version", () =>
        history.engineOf(id, of, (next) => (isStill() ? (own.engine = next) : next.dispose())),
      )
      .catch(
        ({ message }) =>
          void (
            isStill() && fail(`The version of ${Words.moment(one.time)} was not drawn: ${message}`)
          ),
      );
    if (!engine) return undefined;
    const ask = (...question) => engine.ask(...question);
    const since = before
      ? history.sinceThen(before.id, (texts) => ask("before", ...texts.flat()), of)
      : {};
    const [changes, checks, cells, top, changed] = await Promise.all([
      since,
      ask("checks"),
      ask("cells"),
      ask("children", ""),
      of.repository.differences(id, of.files),
    ]);
    if (!isStill()) return void engine.dispose();
    own.engine = undefined; // (from now on it is that of the drawing)
    const by = {
      id: `version ${id}`,
      decide() {},
      showText: (file, line) => showText({ id, was, file, line }),
      hideText,
    };
    const isThere = await proposals.put(
      by,
      {
        past: { id, was, time: one.time, name: one.name, steps },
        engine,
        ask,
        changes: changes.cells && { ...changes, name: whenOf(before) },
        checks,
        cells,
        deck: of.deck,
        home: homeOf(top),
      },
      changed,
      () => isStill() && now.deck === of.deck,
    );
    return isThere && view.look.isText ? showText({ id, was }) : undefined;
  }

  async function showNewest(base, of, isStill) {
    await comparison.withVersion(base, { of });
    return isStill() && view.look.isText && isCompared(({ of: own }) => own && own.id === of.id)
      ? showText(of)
      : undefined;
  }
  async function drawAgainst({ id, was }, isStill) {
    await comparison.withVersion(id, { was });
    return isStill() && view.look.isText && isCompared((since) => since.id === id)
      ? showText({ id, isNow: true })
      : undefined;
  }
  const isCompared = (is) => Boolean(now.since && now.since.isAsked && is(now.since));

  // ------------------------------------------------------------------------------- texts

  const uriOf = ({ deck }, id, file, part = "") =>
    vscode.Uri.from({
      scheme: SCHEME,
      path: part ? `${file}.diff` : file,
      query: `${id} ${deck}`,
      fragment: part,
    });
  async function textAt({ path: file, query, fragment: was }) {
    const [, id, deck] = /^(\S*) (.*)$/.exec(query);
    const read = was
      ? history.differenceOf(deck, was, id, file.slice(0, -5))
      : history.textOf(deck, id, file);
    return read.then(String, () => ""); // (the version does not have this file)
  }
  // The text of a version beside that of the one before, or beside the one that the file has now
  // (`isNow`). `file`: which one; without it the netlist, or another one of its files if that is
  // not different. `line`: what has to be seen
  async function showText({ id, was: first, file, line, isNow }) {
    const { of, one, steps, base } = await find(id, first);
    const was = isNow ? one : base;
    if (!one) return;
    const changed = isNow
      ? await of.repository.differences(id, of.files)
      : await of.repository.changedIn(steps.map((step) => step.id));
    const own =
      file ||
      (changed.includes(of.deck)
        ? of.deck
        : changed.find((one) => of.files.includes(one)) || changed[0] || of.deck);
    const size = (await of.repository.size(id, own)) || 0;
    const name = path.basename(own);
    const at = {
      viewColumn: await editors.column(),
      preserveFocus: true,
      preview: true,
      ...(line && { selection: new vscode.Range(line - 1, 0, line - 1, 0) }),
    };
    const now = isNow ? vscode.Uri.file(own) : uriOf(of, id, own);
    const words = [whenOf(was || one), isNow ? "now" : whenOf(one)].join(" → ");
    await cursor.quietly(async () => {
      if (size <= LARGE && was && changed.includes(own)) {
        return vscode.commands.executeCommand(
          "vscode.diff",
          uriOf(of, was.id, own),
          now,
          `${name}: ${words}`,
          at,
        );
      }
      // (then only what is different, as Git writes it)
      const alone = size > LARGE && was ? uriOf(of, isNow ? of.version.id : id, own, was.id) : now;
      return vscode.window.showTextDocument(await vscode.workspace.openTextDocument(alone), at);
    });
  }
  function hideText() {
    const tabs = vscode.window.tabGroups.all
      .flatMap((group) => group.tabs)
      .filter(
        ({ input }) =>
          input &&
          [input.uri, input.modified, input.original].some((uri) => uri && uri.scheme === SCHEME),
      );
    if (tabs.length) {
      cursor.quietly(() => vscode.window.tabGroups.close(tabs, true)).catch(() => {});
    }
  }

  // ------------------------------------------------------------------------------- names

  // Without `id`: the version that the netlist is now
  async function name(id = (history.open || { version: {} }).version.id) {
    const { of, one } = await find(id);
    if (!one) return;
    const words = await vscode.window.showInputBox({
      title: `A Name for the Version of ${Words.moment(one.time)}`,
      value: one.name,
      prompt:
        "Such as: before the new bias. It is easy to find then, and Git has a tag for it. Without a text it has no name any more.",
    });
    if (words === undefined) return;
    if ((await of.repository.name(id, words)) === false) {
      return void warn(
        `Another version is called “${words.trim()}” already.`,
        "Choose Another Name",
      ).then((isWanted) => isWanted && name(id));
    }
    if (now.since && now.since.id === id && now.since.isAsked) {
      now.since = { ...now.since, name: words.trim() || undefined };
      if (now.changes) now.changes = { ...now.changes, name: nameOf(now.since) };
      tellChanges();
    }
    if (now.draft && now.draft.past && now.draft.past.id === id) {
      now.draft.past.name = words.trim() || undefined;
      view.tell({ type: "draft", draft: { id: now.draft.id, past: now.draft.past } });
    }
    await history.send();
  }

  context.subscriptions.push(
    vscode.workspace.registerTextDocumentContentProvider(SCHEME, {
      provideTextDocumentContent: textAt,
    }),
  );
  return { show, compare, forget, showText, hideText, name };
}

module.exports = { pastOf, whenOf };
