// The connection to Virtuoso: whether there is one, what is wrong with it, and how the user gets
// one. The bridge is on this machine (bridge.js) or on another one, whose address the user gives
// here (far.js). What goes to Virtuoso then is in virtuoso.js.
const vscode = require("vscode");
const os = require("os");
const path = require("path");
const { inform, warn, tellError } = require("./boxes");
const { isSame, keyIn, lastPlace } = require("./bridge");
const { Far, addressIn } = require("./far");
const { short } = require("./files");
const { startLine } = require("./starter");
const { Virtuoso } = require("./virtuoso");

const START =
  "In a terminal, on the machine of Virtuoso or on the computer where you have the bridge, type: virtuoso-bridge start. It prints a line that begins with load: paste that into the main window of Virtuoso (the CIW).";
// (a new line is a paragraph in the list for Virtuoso)
const HOW = `${START} (The command is that of virtuoso-bridge-lite, version 1.1 or later.)\nThis program runs on ${os.hostname()}. If Virtuoso runs on another machine, give its address.`;
const MENU = 'in the main window of Virtuoso (the CIW), in the menu RAMIC > "RAMIC Bridge..."';

// What is wrong, and what helps: the kinds of a Fault (bridge.js), and for the one at an address
// why it is not reached (far.js). `was`: where the bridge was started the last time, if its files
// name another machine
const FAULTS = {
  off: (e, was) => [
    "Virtuoso is not connected",
    !was
      ? HOW
      : `The bridge was last started on ${was.on}, and this program runs on ${os.hostname()}. If Virtuoso still runs on ${was.on}, connect to that machine.\nIf it runs here now, type in a terminal: virtuoso-bridge start, and paste the line that it prints into the main window of Virtuoso (the CIW).`,
  ],
  token: (e, was) =>
    was
      ? FAULTS.off(e, was)
      : [
          "The bridge on this machine does not know this program",
          `It is the one of another user, it has another key, or it is too old.\n${HOW}`,
        ],
  far(e, was) {
    const [title, detail] = FAR[e.why](e);
    return [
      title,
      was ? `${detail} The bridge was last started on ${was.on}, at port ${was.port}.` : detail,
    ];
  },
  busy: () => [
    "Virtuoso is busy",
    "It is still at work, or a dialog is open in it: answer that first.",
  ],
  slow: ({ seconds }) => [
    `Virtuoso did not answer within ${seconds} seconds`,
    "It can still be at work, or a dialog is open in it: answer that first. What you have asked for can be done already, or a little later.",
  ],
  line: () => [
    "The line to Virtuoso broke",
    "What you have asked for can be done there already. Look there, then try it again.",
  ],
  words: ({ message }) => ["This program and Virtuoso do not understand each other", message],
  skill: ({ message }) => ["Virtuoso reports an error", message.slice(0, 300)],
};
const FAR = {
  address: ({ on, message }) => [`"${on}" is not the address of a bridge`, message],
  name: ({ on }) => [
    `This machine knows no other one with the name ${on}`,
    "Give its IP address, or its full name. Or has this machine no network now (VPN)?",
  ],
  silent: ({ on, port }) => [
    `${on} does not answer`,
    `Not at port ${port}, and not to ssh. Is it the right address? Is that machine on, and can this one reach it (VPN, firewall)?`,
  ],
  closed: ({ on, port, user, message }) => [
    `${on} takes no connection from this machine at port ${port}`,
    `At first the bridge takes them from its own machine alone. Either let it take others, too: ${MENU}, switch off "Local connect only (127.0.0.1)" and press "Apply changes" (look at its port again then: it can be another one). Or let ssh get there without a password; now it says "${message.replace(/\.$/, "")}" (to try it in a terminal: ssh ${user ? `${user}@` : ""}${on}).`,
  ],
  tunnel: ({ on }) => [
    `The way to ${on} is closed`,
    "The bridge keeps a tunnel to that machine, and it is not there now. In a terminal, type: virtuoso-bridge start.",
  ],
  none: ({ on, port }) => [
    `No bridge runs on ${on} at port ${port}`,
    `If it runs, its port stands ${MENU}. Otherwise start it. ${START}`,
  ],
  key: ({ on, port }) => [
    `The bridge on ${on} at port ${port} does not know this program`,
    "Each user has a key, and the bridge takes only the one of its own user. So it can be the bridge of somebody else, at another port than yours. If it is yours, give the key.",
  ],
  other: ({ on, port }) => [
    `What answers on ${on} at port ${port} is not the bridge`,
    `Or it is one before version 1.1. The port of the bridge stands ${MENU}.`,
  ],
};
const wordsOf = (e, was) => FAULTS[e.kind](e, was);

const placeOf = ({ far, folder, port }) =>
  [far ? `on ${far}` : "on this machine", folder && `started in ${short(folder)}`, `port ${port}`]
    .filter(Boolean)
    .join(", ");

// Whoever comes while it is under way gets the same answer. With `isNew` they get the one of the
// next time
function once(act) {
  let is;
  const go = () => is || (is = act().finally(() => (is = undefined)));
  return (isNew) => (is && isNew ? is.then(go) : go());
}

// `seen(all)`: these are there
function connectOf({ context, view, recent, seen }) {
  const virtuoso = new Virtuoso(context.asAbsolutePath("virtuoso.il"), {
    post: path.join(context.globalStorageUri.fsPath, "virtuoso", "wanted"),
    start: startLine(vscode.env.appRoot),
  });
  const isAllowed = () => context.globalState.get("virtuoso", false);

  // ------------------------------------------------------------------------ what everybody sees

  // The light on the button. Nobody asks for Virtuoso before the user has allowed it. While another
  // window is in front it is asked now and then: a new one gets the entry for the way back
  // (back.js) also when nobody comes here first. Those here and the one at the address are asked
  // each for itself: a machine that says nothing keeps nobody waiting who is here
  let light;
  let asked = 0;
  // who answered the last time; `far`: null when there is nobody
  const there = { near: [], far: undefined };
  const near = once(async () => {
    [there.near] = await virtuoso.near().catch(() => [[]]);
  });
  const far = once(async () => {
    const { given } = virtuoso;
    const one = given ? await given.find().catch(() => null) : null;
    if (given === virtuoso.given) there.far = one;
  });
  function showLight(isNew) {
    if (
      !isAllowed() ||
      (!isNew && Date.now() - asked < 15000 && !(view.isSeen && vscode.window.state.focused))
    ) {
      return undefined;
    }
    asked = Date.now();
    const here = near(isNew).then(tellLight);
    return Promise.all([
      here,
      far(isNew)
        .then(() => here)
        .then(tellLight),
    ]); // (the address can lead to one here. Then it is that one: it can write into our files)
  }
  function tellLight() {
    const all = virtuoso.inOrder([...(there.far ? [there.far] : []), ...there.near]);
    const [one] = all;
    const { given } = virtuoso;
    if (!one && there.far === undefined) return; // (it can come yet)
    const next = {
      is: !one ? "off" : one.isStuck ? "stuck" : "on",
      where: one ? placeOf(one) : given && given.host && `on ${given.host}`,
    };
    seen(all);
    if (JSON.stringify(next) === JSON.stringify(light)) return;
    light = next;
    view.tell({ type: "light", light });
  }

  // Where the bridge was started the last time, if its files name another machine than this one,
  // and than the one at the address
  function lastOne({ on, port }) {
    const was = lastPlace(virtuoso.where);
    return was && !(isSame(was.on, on) && was.port === port) ? was : undefined;
  }
  const faultOf = (e) => wordsOf(e, lastOne(e));
  // The ways out when nobody is there, each one by what its button says. `again`: tries the same
  // once more, if the user has no other button for that
  function waysOf(e, again) {
    const was = lastOne(e);
    const isFar = e.kind === "far";
    const ways = new Map();
    if (!e.isNobody) return ways;
    if (was) {
      ways.set(`Connect to ${was.on}:${was.port}`, () =>
        use(`${was.on}:${was.port}`).then(connect),
      );
    }
    if (isFar && e.why === "key") ways.set("Give the Key...", () => giveKey(e));
    else if (isFar && e.why !== "address" && again) ways.set("Try Again", again);
    return ways.set(isFar ? "Another Address..." : "Another Machine...", connectFar);
  }
  // What is wrong, with a button for each way out of it. (Nobody waits for the answer: the box can
  // stay open while the user goes on.) `other`: what helps without a bridge: `{ text, line, words
  // }`, `line()` is a line for Virtuoso, and `words` say what to do with it. It names a file of
  // ours, which is not on another machine
  function tellFault(e, other) {
    if (!e.kind) throw e;
    const text = faultOf(e).join(". ").replace(/\n/g, " ");
    const ways = waysOf(e, connect);
    const isHere = other && e.kind !== "far";
    if (!ways.size) return void (/^(skill|words)$/.test(e.kind) ? tellError : warn)(text);
    if (isHere) {
      ways.set("Copy a Line for Virtuoso", () =>
        vscode.env.clipboard.writeText(other.line()).then(() => view.report(other.words)),
      );
    }
    warn(isHere && other.text ? `${text} ${other.text}` : text, ...ways.keys()).then(
      (chosen) => chosen && ways.get(chosen)(),
    );
  }

  // The first time the user is asked: a program that can give commands to Virtuoso should not do it
  // unasked. `found`: the one that is there
  async function allow(found) {
    if (isAllowed()) return true;
    const one = found || (await virtuoso.all(true))[0];
    if (!one) return true; // (who asks it then says how to connect it)
    const detail = `Found: Virtuoso ${placeOf(one)}.\n\nCircuit Workbench opens schematics in it for reading, copies how they are drawn, selects devices and nets, and zooms to them. In Virtuoso, a right click on a symbol gets the entry "Show in Circuit Workbench", and the toolbar of a schematic the button "HSPICE Netlist", which writes the netlist and opens it here. A schematic is changed only when you choose that, and you are asked before the first time.`;
    const isWanted = await vscode.window.showInformationMessage(
      "Show schematics in Virtuoso?",
      { modal: true, detail },
      "Connect",
    );
    if (isWanted) await context.globalState.update("virtuoso", true).then(recent.send);
    return isWanted;
  }

  // ------------------------------------------------------------------------ the user connects it

  // The one at the address that the user has given, or any
  async function find() {
    const { given } = virtuoso;
    const at = given && (await given.find(true));
    const all = await virtuoso.all(true);
    const one = at ? all.find(({ own }) => own === at.own) || at : all[0];
    if (!one) throw all.fault;
    return one;
  }
  // Virtuoso gets the button and the entry for the way back. Nothing has to be open here for that
  async function connect() {
    const { given } = virtuoso;
    let one;
    try {
      one = await (given
        ? vscode.window.withProgress(
            {
              location: vscode.ProgressLocation.Notification,
              title: `Connecting to Virtuoso on ${given.host || given.text}`,
            },
            find,
          )
        : find());
    } catch (e) {
      if (given !== virtuoso.given) return; // (the user has given another address meanwhile)
      return e.why === "key"
        ? giveKey(e)
        : tellFault(e, {
            text: 'Or without a bridge: a line that you paste there gives Virtuoso the button "HSPICE Netlist", which opens the netlist of a schematic here.',
            line: () => virtuoso.always(),
            words:
              "Copied. Paste it into the main window of Virtuoso (the CIW). In the file .cdsinit it gives each Virtuoso the button from its start.",
          });
    }
    if (!(await allow(one))) return;
    await showLight(true);
    const what = `Connected: Virtuoso ${placeOf(one)}. The toolbar of a schematic has the button "HSPICE Netlist" there, and a right click the entry "Show in Circuit Workbench".`;
    if (one.far) {
      return void inform(
        `${what} After them click into this window: it fetches from the other machine what you have chosen.`,
      );
    }
    if (
      !(await inform(
        `${what} With a line in your .cdsinit, each Virtuoso has both from its start.`,
        "Copy This Line",
      ))
    ) {
      return;
    }
    await vscode.env.clipboard.writeText(virtuoso.always());
    view.report(
      "Copied. Put it at the end of the file .cdsinit that Virtuoso reads: in the folder where you start it, or in your home.",
    );
  }

  // The address of the bridge on another machine is a setting. "": it is on this one
  const settings = () => vscode.workspace.getConfiguration("circuit");
  const keys = new Map(); // `keys`: those that the user has given since the start
  // A key is that of the user on a machine, whatever the port, which is another one each time that
  // the system chooses it. But one name can lead to several machines: the tunnels of the user all
  // begin at localhost
  const secretsOf = ({ host, port }) =>
    [`${host}:${port}`, host].map((place) => `key of the bridge on ${place}`);
  const keysOf = async (at) =>
    (
      await Promise.all(secretsOf(at).map((name) => keys.get(name) || context.secrets.get(name)))
    ).filter(Boolean);
  let address = "";
  function follow(text = String(settings().get("virtuosoAddress") || "")) {
    if (text.trim() === address) return;
    address = text.trim();
    if (virtuoso.given) virtuoso.given.close();
    virtuoso.given = address ? new Far(address, { keysOf }) : undefined;
    there.far = undefined;
  }
  async function use(text) {
    follow(text);
    await settings()
      .update("virtuosoAddress", address || undefined, vscode.ConfigurationTarget.Global)
      .then(undefined, (e) => warn(`The address of Virtuoso was not kept: ${e.message}`));
  }
  async function connectFar() {
    const was = lastPlace(virtuoso.where);
    const text = await vscode.window.showInputBox({
      title: "Virtuoso on Another Machine",
      value: address || (was ? `${was.on}:${was.port}` : ""),
      placeHolder: "10.1.2.3:65432",
      ignoreFocusOut: true, // (the user goes to Virtuoso to look)
      prompt: `The IP address or the name of that machine, a colon, and the port of the bridge. Both stand ${MENU}. Leave this empty if Virtuoso runs on this machine.`,
      validateInput: (one) => (one.trim() ? addressIn(one).wrong : undefined),
    });
    if (text === undefined) return;
    await use(text);
    await connect();
  }
  // It goes to no other machine, and not even to that one: both sides only show each other that
  // they have it (bridge.js)
  async function giveKey({ on, port }) {
    const at = { host: on, port };
    const text = await vscode.window.showInputBox({
      title: `The Key of the Bridge on ${on}`,
      password: true,
      ignoreFocusOut: true,
      prompt: `${(await keysOf(at).catch(() => [])).length ? "The bridge does not take the key that you have given. Is the port that of somebody else? If not, type" : "The bridge takes only its own user. Type"} in a terminal on the machine of Virtuoso: cat ~/.virtuoso-bridge/bridge_token, and paste here what it prints.`,
      validateInput: (one) =>
        !one.trim() || keyIn(one)
          ? undefined
          : "A key has 32 digits or more, from 0 to 9 and from a to f",
    });
    const key = keyIn(text || "");
    if (!key) return;
    for (const name of secretsOf(at)) {
      keys.set(name, key);
      // (without that it is asked for again after the next start)
      await context.secrets.store(name, key).then(undefined, () => {});
    }
    await connect();
  }

  follow();
  const lighting = setInterval(() => showLight(), 3000);
  context.subscriptions.push(
    {
      dispose() {
        clearInterval(lighting);
        if (virtuoso.given) virtuoso.given.close();
      },
    },
    vscode.window.onDidChangeWindowState(({ focused }) => {
      if (focused && virtuoso.given) virtuoso.given.wake();
      showLight();
    }),
    vscode.workspace.onDidChangeConfiguration(
      (e) => e.affectsConfiguration("circuit.virtuosoAddress") && follow(),
    ),
  );

  return {
    virtuoso,
    isAllowed,
    allow,
    connect,
    connectFar,
    faultOf,
    waysOf,
    tellFault,
    showLight,
    // A page that knows nothing yet needs it as well
    begin() {
      [light, asked] = [undefined, 0];
      showLight();
    },
  };
}

module.exports = { connectOf };
