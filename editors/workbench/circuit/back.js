// The way back from Virtuoso: what is selected in a schematic there is shown here. The user asks for it there, in the menu of a right
// click, which gets an entry for that; or here, with the command. What Virtuoso does for it is in virtuoso.il.
const vscode = require("vscode");
const { warn, tellError } = require("./boxes");
const { Post } = require("./post");
const { elementOf, netOf, errorIn } = require("./virtuoso");

const ENTRY = "Show in Circuit Workbench"; // (as it is called there)

// `jump`: the way there (jump.js)
function backOf({ context, now, view, drawing, editors, origins, jump }) {
  const { virtuoso, report } = jump;

  // ------------------------------------------------------------------------ the schematic here

  // The cell of the netlist that was written from a schematic: { file, name, line, lib } or { isTop, lib }
  async function cellOf(is) {
    const found = await origins.find([...now.files], is);
    if (found) return found;
    // (when nothing in the netlist says from where it has a cell, it is the one of that name)
    const row = now.rows.find((one) => one.cell.toLowerCase() === is.cell.toLowerCase()), { file, line } = row && row.first !== undefined ? await now.engine.ask("children", row.first) : {};
    return line && !(await origins.at(file, line).catch(() => undefined)) ? { file, line, name: row.cell } : undefined;
  }
  // The element and the net of a level that Virtuoso means by a name. (Of a very large level the engine finds what is like it)
  async function elementIn(level, name) {
    return elementOf(level.count > level.elements.length ? (await now.engine.ask("find", name, 50, level.path)).rows.filter(({ path: at }) => at === level.path) : level.elements, name);
  }
  async function netIn(level, name) {
    return netOf(level, name) ?? (level.count > level.elements.length ? (await now.engine.ask("net", level.path, name, 0)).net : undefined);
  }
  // The level of a schematic `{ lib, cell, view }`: the engine's answer for it, and the `lib` that the netlist has it from; or undefined:
  // the netlist does not have it. A cell can be there many times. Then it is the instance to which the user has gone down in Virtuoso,
  // on the `way` [[lib, cell, view, instance]], or else the one that is nearest to the open level
  async function levelOf({ way, ...is }) {
    const { engine, deck } = now, own = engine && (await cellOf(is));
    if (!own) return undefined;
    const open = async (at) => ({ ...(await engine.ask("children", at)), lib: own.lib });
    const nearest = async (one) => {
      const { path: at, error } = one.isTop ? { path: "" } : await engine.ask("cell", one.name, one.file, one.line, now.level ? now.level.path : "");
      return error ? { error } : open(at);
    };
    const isTopKnown = Boolean(await origins.at(deck).catch(() => undefined));
    for (const [k, [lib, cell, viewName]] of (way || []).entries()) {
      const first = (await cellOf({ lib, cell, view: viewName })) || (!isTopKnown && { isTop: true }); // (none: it is a schematic above those of the netlist)
      let level = first && (await nearest(first));
      for (const [, , , instance] of way.slice(k)) {
        const one = level && !level.error && (await elementIn(level, instance));
        level = one && (await open(level.path ? `${level.path}.${one.name}` : one.name));
      }
      if (level && level.file === own.file && level.line === own.line) return level;
    }
    return nearest(own);
  }

  async function show(level, { lib, cell, insts, nets }) {
    if (level.error) return report(`${cell}: ${level.error}`);
    const parts = await Promise.all((insts || []).map((name) => elementIn(level, name))), all = await Promise.all((nets || []).map((name) => netIn(level, name))), part = parts.find(Boolean), net = all.find((one) => one !== undefined), what = part ? { part: part.name } : net === undefined ? undefined : { net };
    await drawing.go(level.path, { what, isFromText: true });
    if (view.look.isText) await editors.showShown({ name: part && part.name }); // (the text below the drawing goes along)
    const [first] = insts || nets || [], said = [];
    if (!what) said.push(first === undefined ? `Nothing is selected in ${cell} in Virtuoso` : `${first} is not in the netlist of ${cell}`);
    if (level.lib && level.lib !== lib) said.push(`This netlist has ${cell} from the library ${level.lib}`);
    if (said.length) report(said.join(". "));
  }
  const tellAbsent = ({ lib, cell }) => void warn(`The schematic ${cell} of ${lib} is not in this netlist.`);

  // Virtuoso is in front, whatever `window.state` says, and the user wants to look here. No command brings a window to the front, but an
  // address does that belongs to it, and the program has its own kind of them. (VS Code itself would ask first)
  async function comeForward() {
    if (vscode.env.uriScheme !== "circuit-workbench") return;
    const { publisher, name } = context.extension.packageJSON;
    await vscode.env.openExternal(await vscode.env.asExternalUri(vscode.Uri.parse(`${vscode.env.uriScheme}://${publisher}.${name}/front`)));
  }
  context.subscriptions.push(vscode.window.registerUriHandler({ handleUri() {} }));

  // --------------------------------------------------------------------- it is asked for there

  const post = new Post(virtuoso.post, {
    find: levelOf,
    async show(level, wish) {
      comeForward().catch(() => {}); // (then the user goes there by hand)
      await show(level, wish);
      if (view.isOpen) view.focus();
    },
  });

  // The entry in the menus there: each Virtuoso that is seen gets it once
  const known = new Map(); // the name of a Virtuoso => its bridge
  async function enter(all) {
    for (const bridge of all) {
      const { daemon_instance: own = bridge.port } = bridge.daemon;
      if (known.has(own)) continue;
      known.set(own, bridge);
      const is = await virtuoso.enter(bridge).catch((e) => ({ state: "failed", fault: e }));
      if (is.fault && is.fault.kind !== "skill") known.delete(own); // (it is busy, or it was just closed: the next time)
      else if (is.state === "failed") tellError(`Virtuoso did not take the entry "${ENTRY}" into its menu of a right click. The command "Show What Is Selected in Virtuoso" does the same. ${errorIn(is.trouble || (is.fault ? is.fault.message : "It has no such menu")).slice(0, 300)}`);
    }
  }
  // A Virtuoso on another machine cannot write our file. It is asked when the user comes here
  async function fetch() {
    for (const bridge of known.values()) {
      const wish = bridge.far && (await virtuoso.wanted(bridge).catch(() => undefined));
      if (!wish) continue;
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
    if (!now.level || !(await jump.allow())) return;
    const is = await virtuoso.here().catch((e) => { jump.tellFault(e); return false; });
    jump.showLight();
    if (is === false) return;
    if (!is) return report("No schematic is in front in Virtuoso. Click into its window, then try again.");
    const level = await levelOf(is);
    return level ? show(level, is) : tellAbsent(is);
  }

  return { enter, from: fromVirtuoso };
}

module.exports = { backOf };
