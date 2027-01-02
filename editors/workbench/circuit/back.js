// The way back from Virtuoso: what is selected in a schematic there is shown here. The user asks
// for it there, in the menu of a right click, which gets an entry for that; or here, with the
// command. And the button that a schematic there has in its toolbar: it writes the netlist, which
// is opened here. What Virtuoso does for all this is in virtuoso.il.
const vscode = require("vscode");
const path = require("path");
const { fail, warn, tellError } = require("./boxes");
const { short } = require("./files");
const Picked = require("./media/picked");
const Words = require("./media/words");
const { namesIn } = require("./names");
const { Post } = require("./post");
const { errorIn } = require("./virtuoso");

const ENTRY = "Show in Circuit Workbench";
const BUTTON = "HSPICE Netlist"; // (as they are called there)

// `connection`: the one to Virtuoso (connect.js). `button`: the files of the netlists from there
// (button.js). `read`, `readNow`: reads a netlist, or reads the open one again (netlist.js)
function backOf({
  context,
  now,
  view,
  drawing,
  editors,
  origins,
  connection,
  button,
  read,
  readNow,
}) {
  const { virtuoso } = connection;
  const { report } = view;

  // ------------------------------------------------------------------------ the schematic here

  // The cell of the netlist that was written from a schematic: { file, name, line, lib } or {
  // isTop, lib }
  async function cellOf(is) {
    const found = await origins.find([...now.files], is);
    if (found) return found;
    // (when nothing in the netlist says from where it has a cell, it is the one of that name)
    const row = now.rows.find((one) => one.cell.toLowerCase() === is.cell.toLowerCase());
    const { file, line } =
      row && row.first !== undefined ? await now.engine.ask("children", row.first) : {};
    return line && !(await origins.at(file, line).catch(() => undefined))
      ? { file, line, name: row.cell }
      : undefined;
  }
  // What Virtuoso means by the names `insts` and `nets` in a level: see `namesIn`. Of a very large
  // one we have only its blocks. So the engine is asked for all that a netlister usually makes of
  // such a name, and has to search for a few others
  async function namesOf(level, insts, nets) {
    if (level.count <= level.elements.length) return namesIn(level);
    const { engine } = now;
    const letters = ["", ..."abcdefghijklmnopqrstuvwxyz"];
    const { elements = [], nets: wires = [] } = await engine.ask(
      "around",
      level.path,
      0,
      ...insts.flatMap((name) => letters.map((letter) => letter + name)),
      "",
      ...nets,
    );
    const ports = wires.map(({ net }) => [net, net]);
    const { elementOf } = namesIn({ elements });
    const others = await Promise.all(
      insts
        .filter((name) => !elementOf(name))
        .slice(0, 20)
        .map((name) => engine.ask("find", name, 50, level.path)),
    );
    // (the netlist was read again meanwhile)
    if (engine !== now.engine) return namesOf(level, insts, nets);
    return namesIn({
      elements: [
        ...elements,
        ...others.flatMap(({ rows = [] }) => rows).filter(({ path: at }) => at === level.path),
      ],
      ports,
    });
  }
  // The level of a schematic `{ lib, cell, view }`: the engine's answer for it, and the `lib` that
  // the netlist has it from; or undefined: the netlist does not have it. A cell can be there many
  // times. Then it is the instance to which the user has gone down in Virtuoso, on the `way` [[lib,
  // cell, view, instance]], or else the one that is nearest to the open level
  async function levelOf({ way, ...is }) {
    const { engine, deck } = now;
    const own = engine && (await cellOf(is));
    if (!own) return undefined;
    const open = async (at) => ({ ...(await engine.ask("children", at)), lib: own.lib });
    const nearest = async (one) => {
      const { path: at, error } = one.isTop
        ? { path: "" }
        : await engine.ask("cell", one.name, one.file, one.line, now.level ? now.level.path : "");
      return error ? { error } : open(at);
    };
    const isTopKnown = Boolean(await origins.at(deck).catch(() => undefined));
    for (const [k, [lib, cell, viewName]] of (way || []).entries()) {
      const first =
        // (none: it is a schematic above those of the netlist)
        (await cellOf({ lib, cell, view: viewName })) || (!isTopKnown && { isTop: true });
      let level = first && (await nearest(first));
      for (const [, , , instance] of way.slice(k)) {
        const one =
          level && !level.error && (await namesOf(level, [instance], [])).elementOf(instance);
        level = one && (await open(level.path ? `${level.path}.${one.name}` : one.name));
      }
      if (level && level.file === own.file && level.line === own.line) return level;
    }
    return nearest(own);
  }

  // What is selected in the schematic of this level: `{ what, missing }`, as the drawing takes it,
  // and the names that are not in the netlist
  async function selectedIn(level, wish) {
    const [insts, nets] = [wish.insts || [], wish.nets || []];
    const { elementOf, netOf } = await namesOf(level, insts, nets);
    const isThere = (one) => one !== undefined;
    return {
      what: Picked.of(
        insts
          .map(elementOf)
          .filter(isThere)
          .map(({ name }) => name),
        nets.map(netOf).filter(isThere),
      ),
      missing: [
        ...insts.filter((name) => !elementOf(name)),
        ...nets.filter((name) => netOf(name) === undefined),
      ],
    };
  }
  // The text below the drawing goes along. When something is selected there it opens for that,
  // unless the user has closed it once
  async function bringText(what) {
    const { isText, isTextClosed } = view.look;
    if (what && !isText && !isTextClosed) view.setLook({ isText: true });
    if (view.look.isText) await editors.showShown({ what });
  }

  async function show(level, wish) {
    const { lib, cell } = wish;
    const said = [];
    if (level.error) return report(`${cell}: ${level.error}`);
    const { what, missing } = await selectedIn(level, wish);
    await drawing.go(level.path, { what, isFromText: true });
    await bringText(what);
    if (missing.length) {
      said.push(
        `${Words.names(missing, 4)} ${missing.length > 1 ? "are" : "is"} not in the netlist of ${cell}`,
      );
    } else if (!what) said.push(`Nothing is selected in ${cell} in Virtuoso`);
    if (level.lib && level.lib !== lib) {
      said.push(`This netlist has ${cell} from the library ${level.lib}`);
    }
    if (said.length) report(said.join(". "));
  }
  const tellAbsent = ({ lib, cell }) =>
    void warn(
      now.deck
        ? `The schematic ${cell} of ${lib} is not in this netlist.`
        : `No netlist is open that has the schematic ${cell} of ${lib}. The button "${BUTTON}" in its toolbar writes one.`,
    );

  // The netlist that the button there has written: it is opened at the schematic that is in front
  // there. `bridge`: see button.js
  async function openNetlist(wish, bridge) {
    const {
      cell,
      top: [, design],
    } = wish;
    const { file, changed } =
      (await button
        .take(wish, bridge)
        .catch((e) =>
          e.kind
            ? connection.tellFault(e)
            : fail(`The netlist of ${design} was not opened: ${e.message}`),
        )) || {};
    if (!file) return;
    let to;
    const find = async () => {
      const level = await levelOf(wish);
      return (to =
        level && !level.error
          ? { at: level.path, what: (await selectedIn(level, wish)).what }
          : undefined);
    };
    if (file !== now.deck) await read(file, find);
    else {
      await readNow();
      if (await find()) await drawing.go(to.at, { what: to.what, isFromText: true });
    }
    await editors.settle(file);
    if (to) await bringText(to.what);
    if (now.deck !== file || now.unread) return; // (it is said why)
    report(
      `${changed ? `${path.basename(changed)} was changed here, so it stays. The new netlist` : "The netlist that Virtuoso has written"} is ${short(file)}${to ? "" : `. The schematic ${cell} is not in it`}`,
    );
  }

  // Virtuoso is in front, whatever `window.state` says, and the user wants to look here. No command
  // brings a window to the front, but an address does that belongs to it, and the program has its
  // own kind of them. (VS Code itself would ask first)
  async function comeForward() {
    if (vscode.env.uriScheme !== "circuit-workbench") return;
    const { publisher, name } = context.extension.packageJSON;
    await vscode.env.openExternal(
      await vscode.env.asExternalUri(
        vscode.Uri.parse(`${vscode.env.uriScheme}://${publisher}.${name}/front`),
      ),
    );
  }
  context.subscriptions.push(vscode.window.registerUriHandler({ handleUri() {} }));

  // --------------------------------------------------------------------- it is asked for there

  // The same wish can come twice from a Virtuoso on another machine: when the answer to the first
  // question was lost on its way, and by the file as well as over the bridge, when both machines
  // have the same home
  let last;
  function isNew(wish) {
    const one = JSON.stringify(wish);
    const is = one !== last;
    last = one;
    return is;
  }

  // (a window that has an older netlist of the same design shows the new one, whether it is in
  // front or not)
  const post = new Post(virtuoso.post, async (wish, isInFront) => {
    if (
      wish.netlist &&
      (virtuoso.given || there.some(({ far }) => far)) &&
      !(await button.isHere(wish))
    ) {
      return undefined;
    } // (it comes over the bridge: `fetch`)
    if (wish.netlist) {
      return {
        turn: now.deck && button.isOf(now.deck, wish) ? 0 : isInFront ? 1 : 2,
        act: () => inFront(wish, () => openNetlist(wish)),
      };
    }
    const level = await levelOf(wish);
    return level && { turn: isInFront ? 0 : 1, act: () => inFront(wish, () => show(level, wish)) };
  });
  async function inFront(wish, act) {
    if (!isNew(wish)) return;
    comeForward().catch(() => {}); // (then the user goes there by hand)
    await act();
    if (view.isOpen) view.focus();
  }

  // The entry in the menus there, and the button: each Virtuoso that is seen gets them once
  const known = new Set(); // the names of those that have them
  let there = [];
  // those that answered when somebody looked the last time, and of them those that can be told
  // something
  let awake = [];
  async function enter(all) {
    const before = awake;
    [there, awake] = [all, all.filter(({ isStuck }) => !isStuck)];
    for (const bridge of awake) {
      const { own, way, far } = bridge;
      if (!known.has(own)) await enterOne(bridge);
      else if (before.some((one) => one.own === own && one.way === way)) continue;
      // (somebody can have started this program for it, or wanted it while no way led there)
      if (far && known.has(own) && vscode.window.state.focused) fetch();
    }
  }
  async function enterOne(bridge) {
    known.add(bridge.own);
    const is = await virtuoso.enter(bridge).catch((e) => ({ state: "failed", fault: e }));
    if (is.fault && is.fault.kind !== "skill") {
      known.delete(bridge.own);
    } // (it is busy, or it was just closed: the next time)
    else if (is.state === "failed") {
      tellError(
        `Virtuoso did not take the entry "${ENTRY}" into its menu of a right click. The command "Show What Is Selected in Virtuoso" does the same. ${errorIn(is.trouble || (is.fault ? is.fault.message : "It has no such menu")).slice(0, 300)}`,
      );
    } else if (is.button === "failed") {
      tellError(
        `Virtuoso did not take the button "${BUTTON}" into the toolbar of a schematic. A right click beside all devices has it in its menu, as "${BUTTON} in Circuit Workbench". ${errorIn(is.buttonTrouble || "It has no such toolbar").slice(0, 300)}`,
      );
    }
  }
  // A Virtuoso on another machine cannot write our file. It is asked when the user comes here
  async function fetch() {
    for (const bridge of awake.filter(({ far }) => far)) {
      const wish = await virtuoso.wanted(bridge).catch(() => undefined);
      if (!wish || !isNew(wish)) continue;
      if (wish.netlist) return openNetlist(wish, bridge);
      const level = await levelOf(wish);
      return level ? show(level, wish) : tellAbsent(wish);
    }
  }
  function come() {
    if (!vscode.window.state.focused) return;
    post.come();
    fetch();
  }
  context.subscriptions.push(post, vscode.window.onDidChangeWindowState(come));
  come();

  // ---------------------------------------------------------------------- it is asked for here

  // The schematic that is in front in Virtuoso, with what is selected in it
  async function fromVirtuoso() {
    if (!now.level || !(await connection.allow())) return;
    const is = await virtuoso.here().catch((e) => {
      connection.tellFault(e);
      return false;
    });
    connection.showLight();
    if (is === false) return;
    if (!is) {
      return report("No schematic is in front in Virtuoso. Click into its window, then try again.");
    }
    const level = await levelOf(is);
    return level ? show(level, is) : tellAbsent(is);
  }

  return { enter, from: fromVirtuoso, begin: () => post.begin() };
}

module.exports = { backOf };
