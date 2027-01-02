// The connection to Virtuoso as the user gets it: the plugin in a window without a screen
// (window.js), with real connections to a stand-in for the bridge (bridge.js), on this machine or
// on another one
const test = require("node:test");
const assert = require("node:assert/strict");
const { execFileSync } = require("child_process");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { Fault } = require("../bridge");
const { THERE, newKey, homeOf, bridgeOf, sshOf } = require("./bridge");
const { Cadence } = require("./cadence");
const { nested, calls } = require("./library");
const { netlist } = require("./netlister");
const { windowOf, until } = require("./window");

const ENTRY = "Show in Circuit Workbench";
const SETTING = "circuit.virtuosoAddress";
const ALLOWED = { circuit: { virtuoso: true } }; // (the user has said yes to it before)
const OFF = /^Virtuoso is not connected\. /;
const ADDRESS = /^Virtuoso on Another Machine$/;
const KEY = /^The Key of the Bridge on /;
const ALLOW = /^Show schematics in Virtuoso\?$/;
const CONNECTED = /^Connected: Virtuoso /;

// A user who has a Virtuoso with the bridge, over `there`. `isShared`: both machines have the same
// home, and so the key is here, too. `host`: from where the bridge takes connections. `says`: ssh
// does not get there. `files`: in the home, and `secrets`: what was kept; both can be made of the
// bridge. `isBehind`: another window is in front
async function start(
  t,
  {
    isShared,
    host,
    says,
    settings = () => ({}),
    state,
    secrets: keptOf = () => ({}),
    files = () => ({}),
    isBehind,
  } = {},
) {
  const v = calls(new Cadence(nested()));
  const there = await bridgeOf(t, { host, ask: (line) => v.ask(line) });
  const over = homeOf(t, there.key);
  const own = isShared ? over : homeOf(t);
  const ssh = sshOf(t, { home: over.home, says });
  const place = `${THERE}:${there.port}`;
  const secrets = keptOf(there);
  for (const [name, what] of Object.entries(files(there))) own.write(name, what);
  const names = { HOME: own.home, VB_REMOTE_SCRATCH_ROOT: own.home };
  const before = Object.keys(names).map((name) => [name, process.env[name]]);
  Object.assign(process.env, names);
  t.after(() => {
    for (const [name, value] of before) {
      if (value === undefined) delete process.env[name];
      else process.env[name] = value;
    }
  });
  const w = windowOf(t, {
    settings: { "circuit.engine": process.env.CIRCUIT_ENGINE, ...settings(place) },
    state,
  });
  // (whoever runs this test can have a bridge among their processes)
  Object.assign(require("../bridge"), { running: () => [] });
  if (isBehind) w.focus(false);
  await w.start("circuit", { secrets });
  const page = w.pages["circuit.schematic"];
  return {
    w,
    v,
    page,
    there,
    over,
    own,
    ssh,
    place,
    secrets,
    light: () => (page.last("light") || {}).light,
    // A command, and what the user answers. It is over when all of that is said. Then: [[the text
    // of a box, its buttons]]
    async run(name, ...answers) {
      w.boxes.splice(0);
      w.answers.push(...answers);
      await w.run(`circuit.${name}`);
      await until(() => !w.answers.length, `the box ${w.answers.map(([is]) => is)}`);
      return w.boxes.map(({ text, rows }) => [text, rows]);
    },
  };
}
const on = ({ port }) => ({ is: "on", where: `on ${THERE}, port ${port}` });
const LAST = ({ port }, on = THERE) => ({
  ".local/state/virtuoso_bridge/state.json": { mode: "local", port, daemon_endpoint_hostname: on },
}); // where the bridge was started the last time

test("Virtuoso on another machine: the user gives its address, and ssh leads to it", async (t) => {
  const { w, v, page, light, run, there, own, ssh, place, secrets } = await start(t);
  const boxes = await run(
    "connect",
    [OFF, "Another Machine..."],
    [ADDRESS, ` ${place} `],
    [ALLOW, "Connect"],
    [CONNECTED, undefined],
  );
  assert.deepEqual(
    boxes.map(([, buttons]) => buttons),
    [["Another Machine...", "Copy a Line for Virtuoso"], [], ["Connect"], ["OK"]],
  );
  assert.match(boxes[0][0], /If Virtuoso runs on another machine, give its address\./);
  assert.equal(
    boxes[3][0],
    `Connected: Virtuoso on ${THERE}, port ${there.port}. The toolbar of a schematic has the button "HSPICE Netlist" there, and a right click the entry "Show in Circuit Workbench". After them click into this window: it fetches from the other machine what you have chosen.`,
  );
  assert.deepEqual(
    [w.settings[SETTING], light(), ssh.starts().length, page.last("start").isConnected, secrets],
    [place, on(there), 1, true, {}],
  );
  // it is one like those here: a right click there is shown here, and a device here is shown there
  own.write("netlist", netlist(v, "comp_lib", "tb_chain"));
  await w.circuit.open(path.join(own.home, "netlist"));
  await until(
    () => there.lines.some((line) => /CwbEnter\("" ""\)$/.test(line)),
    "that Virtuoso knows of us",
  ); // (it cannot write into our files, or start this program)
  w.focus(false);
  v.ask('CwbJump("comp_lib" "tb_chain" "schematic" nil nil)');
  v.descend("I1");
  v.rightClick("I3", ENTRY);
  w.focus(true);
  await until(() => page.last("level").level.path === "xi1", "what was clicked there");
  page.tells("virtuoso", { at: "", what: { part: "xi1" } });
  await until(
    () =>
      page
        .all("say")
        .some(({ text }) => /^Virtuoso shows tb_chain of comp_lib, I1 selected/.test(text)),
    "the answer of Virtuoso",
  );
  assert.equal(ssh.starts().length, 1);
  // the program ends
  const [folder] = ssh
    .starts()
    .map((words) => path.dirname(words[words.indexOf("-L") + 1].split(":")[0]));
  w.close();
  assert.equal(fs.existsSync(folder), false);
});

test("Virtuoso on another machine: it is connected again when the program starts", async (t) => {
  const { light, there, ssh, w } = await start(t, {
    settings: (place) => ({ [SETTING]: `me@${place}` }),
    state: ALLOWED,
  });
  await until(() => light() && light().is === "on", "the light");
  assert.deepEqual(
    [light(), ssh.starts().length, ssh.starts()[0].slice(-4, -1), w.boxes],
    [on(there), 1, ["-l", "me", THERE], []],
  );
});

test("Virtuoso on another machine: a key that the user has given is still there after a start, also for another port", async (t) => {
  const { light, there, ssh, w } = await start(t, {
    host: THERE,
    settings: (place) => ({ [SETTING]: place }),
    state: ALLOWED,
    secrets: ({ key }) => ({ [`key of the bridge on ${THERE}`]: key }),
  });
  await until(() => light() && light().is === "on", "the light");
  assert.deepEqual([light(), ssh.starts(), w.boxes], [on(there), [], []]);
});

test("the light: yellow while a dialog is open in Virtuoso, which gets nothing from here then", async (t) => {
  const key = newKey();
  const here = await bridgeOf(t, { key });
  const pause = () => new Promise((done) => setTimeout(done, 150));
  here.lane = "modal";
  const { w, page, light } = await start(t, {
    state: ALLOWED,
    files: () => ({ ".virtuoso-bridge/bridge_token": key, ...LAST(here, os.hostname()) }),
  });
  const is = (what) => ({ is: what, where: `on this machine, port ${here.port}` });
  await until(light, "the light");
  await pause();
  assert.deepEqual([light(), here.lines], [is("stuck"), []]);
  // while another window is in front it is not asked all the time
  const { hellos } = here;
  w.focus(false);
  await pause();
  assert.equal(here.hellos, hellos);
  here.lane = "idle";
  w.focus(true);
  await until(() => here.lines.some((line) => /CwbEnter\(/.test(line)), "that it has the entry");
  assert.deepEqual(light(), is("on"));
  // a page that begins anew has none yet
  page.says.splice(0);
  page.begin();
  await until(light, "the light");
  assert.deepEqual(light(), is("on"));
});

test("Virtuoso on another machine: ssh does not get there, and the user opens the bridge for others", async (t) => {
  const { w, run, there, place, secrets, light } = await start(t, {
    says: "me@ws7: Permission denied (publickey,password).",
    state: ALLOWED,
  });
  const [, [text, buttons]] = await run(
    "connectFar",
    [ADDRESS, `me@${place}`],
    [/ takes no connection from this machine at port /, undefined],
  );
  assert.deepEqual(
    [text, buttons],
    [
      `${THERE} takes no connection from this machine at port ${there.port}. At first the bridge takes them from its own machine alone. Either let it take others, too: in the main window of Virtuoso (the CIW), in the menu RAMIC > "RAMIC Bridge...", switch off "Local connect only (127.0.0.1)" and press "Apply changes" (look at its port again then: it can be another one). Or let ssh get there without a password; now it says "me@ws7: Permission denied (publickey,password)" (to try it in a terminal: ssh me@${THERE}).`,
      ["Try Again", "Another Address..."],
    ],
  );
  await until(light, "the light");
  assert.deepEqual(
    [light(), w.settings[SETTING]],
    [{ is: "off", where: `on ${THERE}` }, `me@${place}`],
  );
  await there.close();
  await bridgeOf(t, { key: there.key, host: THERE, port: there.port });
  // it wants its key now. What is no key is not taken, and that of somebody else does not fit
  assert.deepEqual(
    [
      (await run("connect", [KEY, "no idea"])).map(([title]) => title),
      w.boxes[0].wrong,
      w.boxes[0].detail,
    ],
    [
      [`The Key of the Bridge on ${THERE}`],
      "A key has 32 digits or more, from 0 to 9 and from a to f",
      "The bridge takes only its own user. Type in a terminal on the machine of Virtuoso: cat ~/.virtuoso-bridge/bridge_token, and paste here what it prints.",
    ],
  );
  await run("connect", [KEY, newKey()], [KEY, `${there.key}\n`], [CONNECTED, undefined]);
  assert.match(
    w.boxes[1].detail,
    /^The bridge does not take the key that you have given\. Is the port that of somebody else\?/,
  );
  assert.deepEqual(
    [secrets, light().is],
    [
      {
        [`key of the bridge on ${place}`]: there.key,
        [`key of the bridge on ${THERE}`]: there.key,
      },
      "on",
    ],
  ); // (the next port can be another one)
  assert.ok(
    !JSON.stringify([w.settings, w.boxes, w.circuitContext.globalState.values]).includes(there.key),
  ); // (it is nowhere else)
});

test("Virtuoso on another machine: what is wrong is said, with a way out of it", async (t) => {
  const { w, page, run, there, place, ssh, own, v } = await start(t, {
    isShared: true,
    says: "ssh: connect to host 127.0.0.2 port 22: Connection refused",
    state: ALLOWED,
  });
  const titleOf = ([text]) => text.split(". ")[0];
  const CLOSED = / takes no connection from this machine /;
  assert.deepEqual(
    [(await run("connectFar", [ADDRESS, "ws7"])).length, w.boxes[0].wrong, w.settings[SETTING]],
    [
      1,
      "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432",
      undefined,
    ],
  ); // (the box does not take it)
  const other = net.createServer((socket) => socket.end("220 ws7 FTP server ready\r\n"));
  await new Promise((done) => other.listen(0, THERE, done));
  t.after(() => other.close());
  // something else is at that port. Then it is the right one, but the bridge takes nobody from
  // here, until the user has changed that
  const [, first, , second] = await run(
    "connectFar",
    [ADDRESS, `${THERE}:${other.address().port}`],
    [/ is not the bridge\. /, "Another Address..."],
    [ADDRESS, place],
    [CLOSED, undefined],
  );
  assert.deepEqual(
    [first, second].map((one) => [titleOf(one), one[1]]),
    [
      [
        `What answers on ${THERE} at port ${other.address().port} is not the bridge`,
        ["Try Again", "Another Address..."],
      ],
      [
        `${THERE} takes no connection from this machine at port ${there.port}`,
        ["Try Again", "Another Address..."],
      ],
    ],
  );
  // (what was typed before is there again)
  assert.equal(w.boxes[2].value, `${THERE}:${other.address().port}`);
  // a schematic is wanted there meanwhile. (A line to paste would name a file that is not on that
  // machine)
  own.write("netlist", netlist(v, "comp_lib", "tb_chain"));
  await w.circuit.open(path.join(own.home, "netlist"));
  w.boxes.splice(0);
  let again;
  w.answers.push([
    CLOSED,
    () =>
      new Promise((done) => {
        again = () => done("Try Again");
      }),
  ]);
  page.tells("virtuoso", { at: "", what: { part: "xi1" } });
  await until(() => again, "the box");
  assert.deepEqual(w.boxes[0].rows, ["Try Again", "Another Address..."]);
  const starts = ssh.starts().length;
  await there.close();
  await bridgeOf(t, { key: there.key, host: THERE, port: there.port, ask: (line) => v.ask(line) });
  w.answers.push([CONNECTED, undefined]);
  again();
  await until(() => !w.answers.length, "the connection");
  assert.equal(ssh.starts().length, starts);
});

test("Virtuoso on another machine: ssh gets there, but makes no tunnel", async (t) => {
  const { run, ssh, place } = await start(t, { state: ALLOWED });
  ssh.change({ lacks: "Could not request local forwarding." });
  const [, [text, buttons]] = await run(
    "connectFar",
    [ADDRESS, place],
    [/ takes no connection from this machine /, undefined],
  );
  assert.match(
    text,
    /; now it says "Could not request local forwarding" \(to try it in a terminal: ssh 127\.0\.0\.2\)\.$/,
  );
  assert.deepEqual(buttons, ["Try Again", "Another Address..."]);
});

test("the bridge was started on another machine the last time: one click connects it", async (t) => {
  const { w, run, there, place } = await start(t, {
    isShared: true,
    host: THERE,
    state: ALLOWED,
    files: LAST,
  });
  const WAS = new RegExp(`^Virtuoso is not connected\\. The bridge was last started on ${THERE}, `);
  const [[, buttons]] = await run("connect", [WAS, `Connect to ${place}`], [CONNECTED, undefined]);
  assert.deepEqual(
    [buttons, w.settings[SETTING], there.hellos > 0],
    [[`Connect to ${place}`, "Another Machine...", "Copy a Line for Virtuoso"], place, true],
  );
  // back to a Virtuoso on this machine: the box is empty then
  await run("connectFar", [ADDRESS, ""], [WAS, "Another Machine..."], [ADDRESS, undefined]);
  assert.deepEqual(
    [w.boxes.map(({ value }) => value), SETTING in w.settings],
    [[place, undefined, place], false],
  );
  // on this machine somebody else has a bridge, at the same port
  const { close } = await bridgeOf(t, { port: there.port });
  await run("connect", [WAS, `Connect to ${place}`], [CONNECTED, undefined]);
  assert.equal(w.settings[SETTING], place);
  await close();
});

// The machine at the address says nothing: that takes a while each time
async function silent(t) {
  const server = net.createServer(() => {});
  await new Promise((done) => server.listen(0, THERE, done));
  t.after(() => server.close());
  return `${THERE}:${server.address().port}`;
}
test("a Virtuoso here, and a machine at the address that says nothing: nobody waits for it", async (t) => {
  const address = await silent(t);
  const key = newKey();
  const here = await bridgeOf(t, { key });
  const began = Date.now();
  const { light, there } = await start(t, {
    state: ALLOWED,
    settings: () => ({ [SETTING]: address }),
    says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out",
    files: () => ({ ".virtuoso-bridge/bridge_token": key, ...LAST(here, os.hostname()) }),
  });
  await until(light, "the light");
  assert.deepEqual(
    [light(), there.hellos, Date.now() - began < 2000],
    [{ is: "on", where: `on this machine, port ${here.port}` }, 0, true],
  );
  await until(
    () => here.lines.some((line) => /CwbEnter\(".*wanted" /.test(line)),
    "that it has the entry",
  );
});

test("while the machine at the address says nothing, the light tells nothing, and the user can give another address", async (t) => {
  const address = await silent(t);
  const { w, light, there, place, run } = await start(t, {
    isShared: true,
    host: THERE,
    state: ALLOWED,
    settings: () => ({ [SETTING]: address }),
  });
  const first = w.run("circuit.connect");
  await new Promise((done) => setTimeout(done, 300));
  assert.equal(light(), undefined);
  await run("connectFar", [ADDRESS, place], [CONNECTED, undefined]);
  assert.deepEqual([light(), w.settings[SETTING]], [on(there), place]);
  await first;
  assert.equal(w.boxes.length, 2); // (nothing is said of the one before)
});

test("Virtuoso was started on another machine than the one at the address", async (t) => {
  const { w, run, there, place } = await start(t, {
    isShared: true,
    host: THERE,
    says: "me@ws7: Permission denied (publickey).",
    state: ALLOWED,
    settings: () => ({ [SETTING]: `${THERE}:9` }),
    files: LAST,
  });
  const [[text, buttons]] = await run(
    "connect",
    [/ takes no connection from this machine at port 9\. /, `Connect to ${place}`],
    [CONNECTED, undefined],
  );
  assert.deepEqual(
    [text.split("). ").pop(), buttons, w.settings[SETTING]],
    [
      `The bridge was last started on ${THERE}, at port ${there.port}.`,
      [`Connect to ${place}`, "Try Again", "Another Address..."],
      place,
    ],
  );
});

test("what is wrong is said: how long it took, that a name can need the network, and where the bridge was started, unless it is this place", async (t) => {
  const { w, there } = await start(t, { isShared: true, files: LAST });
  const subscriptions = [];
  const { faultOf } = require("../connect").connectOf({
    context: { ...w.circuitContext, subscriptions },
    view: {},
    recent: {},
    seen() {},
  });
  const said = (kind, more) => faultOf(new Fault(kind, "", more)).join(". ");
  for (const one of subscriptions) one.dispose();
  for (const seconds of [20, 90]) {
    assert.equal(
      said("slow", { seconds }).split(". ")[0],
      `Virtuoso did not answer within ${seconds} seconds`,
    );
  }
  assert.match(
    said("far", { why: "name", on: "ws7", port: 65432 }),
    /^This machine knows no other one with the name ws7\. Give its IP address, or its full name\. Or has this machine no network now \(VPN\)\?/,
  );
  assert.deepEqual(
    [there.port, there.port + 1].map((port) =>
      / was last started on /.test(said("far", { why: "none", on: THERE, port })),
    ),
    [false, true],
  );
});

test("the bridge on this machine is that of somebody else", async (t) => {
  const { run } = await start(t, {
    state: ALLOWED,
    files: (there) => ({
      ".virtuoso-bridge/bridge_token": newKey(),
      ...LAST(there, os.hostname()),
    }),
  });
  const [[text, buttons]] = await run("connect", [
    /^The bridge on this machine does not know this program\. It is the one of another user, /,
    undefined,
  ]);
  assert.deepEqual(
    [/If Virtuoso runs on another machine, give its address\./.test(text), buttons],
    [true, ["Another Machine...", "Copy a Line for Virtuoso"]],
  );
});

test("the address leads to this machine: to a tunnel that the user has made, or to a Virtuoso here", async (t) => {
  const settings = (place) => ({ [SETTING]: place.replace(THERE, "localhost") });
  const COMES =
    / After them click into this window: it fetches from the other machine what you have chosen\.$/;
  const filesOf = ({ lines }) =>
    lines
      .map((line) => (/CwbEnter\("(.*?)" ".*"\)$/.exec(line) || [])[1])
      .filter((file) => file !== undefined); // where Virtuoso writes what the user wants to see here
  const one = await start(t, { state: ALLOWED, settings });
  const [[key], [text]] = await one.run("connect", [KEY, one.there.key], [CONNECTED, undefined]);
  await until(() => filesOf(one.there).length, "that Virtuoso knows of us");
  assert.deepEqual(
    [key, text.split(". ")[0], COMES.test(text), filesOf(one.there), one.ssh.starts()],
    [
      "The Key of the Bridge on localhost",
      `Connected: Virtuoso on localhost, port ${one.there.port}`,
      true,
      [""],
      [],
    ],
  );
  one.w.close();
  const own = await start(t, {
    state: ALLOWED,
    settings,
    isShared: true,
    files: (there) => LAST(there, os.hostname()),
  });
  const [[is, buttons]] = await own.run("connect", [CONNECTED, undefined]);
  await until(() => filesOf(own.there).length, "that Virtuoso knows of us");
  assert.deepEqual(
    [is.split(". ")[0], buttons, filesOf(own.there).map((file) => path.basename(file))],
    [`Connected: Virtuoso on this machine, port ${own.there.port}`, ["Copy This Line"], ["wanted"]],
  );
});

// so often it was asked for what was clicked there
const taken = ({ lines }) => lines.filter((line) => line.endsWith("CwbTake() 'define)")).length;
test("what was clicked in a Virtuoso on another machine is fetched by the window that is in front, and by no other one", async (t) => {
  const { w, there } = await start(t, {
    state: ALLOWED,
    settings: (place) => ({ [SETTING]: place }),
    isBehind: true,
  });
  await until(
    () => there.lines.some((line) => /CwbEnter\(/.test(line)),
    "that Virtuoso knows of us",
  );
  await new Promise((done) => setTimeout(done, 150));
  assert.equal(taken(there), 0);
  w.focus(true);
  await until(() => taken(there), "that it is asked");
});

test("what was clicked in a Virtuoso on another machine: also when the line broke meanwhile, and from no other Virtuoso", async (t) => {
  const { w, v, page, run, there, own, ssh } = await start(t, {
    state: ALLOWED,
    settings: (place) => ({ [SETTING]: place }),
  });
  own.write("netlist", netlist(v, "comp_lib", "tb_chain"));
  await w.circuit.open(path.join(own.home, "netlist"));
  await run("connect", [CONNECTED, undefined]);
  // (somebody can have started this program for what they want to see)
  await until(() => taken(there), "that it is asked");
  w.focus(false);
  v.ask('CwbJump("comp_lib" "tb_chain" "schematic" nil nil)');
  v.descend("I1");
  v.rightClick("I3", ENTRY);
  const [words] = ssh.starts();
  const [end] = words[words.indexOf("-L") + 1].split(":");
  execFileSync("pkill", ["-f", end]);
  await until(() => !fs.existsSync(end), "the end of ssh");
  w.focus(true);
  await until(() => page.last("level").level.path === "xi1", "what was clicked there");
  assert.equal(ssh.starts().length, 2);
  // the user goes to another one. That of before is not asked any more
  const next = await bridgeOf(t, { host: THERE, key: there.key, ask: (line) => v.ask(line) });
  await run("connectFar", [ADDRESS, `${THERE}:${next.port}`], [CONNECTED, undefined]);
  await until(() => taken(next), "that it is asked");
  const [before, now] = [there, next].map(taken);
  w.focus(false);
  w.focus(true);
  await until(() => taken(next) > now, "that it is asked again");
  assert.equal(taken(there), before);
});

test("what is asked for there while Virtuoso is at work: its answer comes too late, and nothing is lost or shown twice", async (t) => {
  const { w, v, page, run, there, own } = await start(t, {
    state: ALLOWED,
    settings: (place) => ({ [SETTING]: place }),
  });
  const asked = (line) => there.lines.filter((one) => one.endsWith(`${line} 'define)`)).length;
  const come = async () => {
    const before = asked("CwbTake()");
    w.focus(false);
    w.focus(true);
    await until(() => asked("CwbTake()") > before, "that it is asked");
  };
  own.write("netlist", netlist(v, "comp_lib", "tb_chain"));
  await w.circuit.open(path.join(own.home, "netlist"));
  await run("connect", [CONNECTED, undefined]);
  await until(() => asked("CwbTake()"), "that it is asked");
  v.ask('CwbJump("comp_lib" "tb_chain" "schematic" nil nil)');
  v.descend("I1");
  v.rightClick("I3", ENTRY);
  there.late = /CwbTake/;
  await come();
  assert.equal(page.last("level").level.path, "");
  // the next time it is there. That we have it, Virtuoso does not hear: so it gives it once more
  there.late = undefined;
  const { ask } = v;
  v.ask = (line) => (/CwbTaken/.test(line) ? "nil" : ask.call(v, line));
  await come();
  await until(() => page.last("level").level.path === "xi1", "what was clicked there");
  page.tells("go", { path: "" });
  await until(() => page.last("level").level.path === "", "that the user goes on");
  await come();
  await new Promise((done) => setTimeout(done, 100));
  assert.equal(page.last("level").level.path, "");
  // the same is wanted again
  v.ask = ask;
  w.focus(false);
  v.rightClick("I3", ENTRY);
  w.focus(true);
  await until(() => page.last("level").level.path === "xi1", "what was clicked there");
  await until(() => ask.call(v, "CwbWish") === "nil", "that Virtuoso knows it");
});

// Then the line for .cdsinit names a file that is on both machines: this program reads it, although
// Virtuoso is on the other one
test("both machines have the same home, but not all their disks", async (t) => {
  const { w, v, page, run, own, there, light } = await start(t, {
    state: ALLOWED,
    settings: (place) => ({ [SETTING]: place }),
  });
  const post = path.join(w.own, "circuit/virtuoso/wanted");
  const disk = path.join(own.home, "disk");
  const unseen = `${disk}-of-the-other-machine`;
  const { ask } = v;
  own.write("netlist", netlist(v, "comp_lib", "tb_chain"));
  await w.circuit.open(path.join(own.home, "netlist"));
  v.home = disk;
  fs.mkdirSync(unseen);
  // (only Virtuoso sees that one, so it is there while Virtuoso answers. But not for CwbTake and
  // CwbTaken, which do not need it: right after them this program looks for the netlist on its own
  // disks, and could find it in that moment)
  v.ask = function (line) {
    if (/ CwbTaken?\(/.test(line)) return ask.call(this, line);
    fs.renameSync(unseen, disk);
    try {
      return ask.call(this, line);
    } finally {
      fs.renameSync(disk, unseen);
    }
  };
  v.ask(fs.readFileSync(path.join(__dirname, "../virtuoso.il"), "utf8"));
  await run("connect", [CONNECTED, undefined]);
  await until(() => ask.call(v, "CwbPosts") === '("")', "that Virtuoso knows of us");
  // (and it knows our file, too. This window was there last over the bridge)
  v.ask(`CwbEnter("${post}" "") CwbCame("")`);
  v.ask('CwbJump("comp_lib" "tb_chain" "schematic" nil nil)');
  // what is selected needs no more than the file: the user does not even have to click into this
  // window. And it is shown once
  w.focus(false);
  v.descend("I1");
  v.rightClick("I3", ENTRY);
  await until(() => page.last("level").level.path === "xi1", "what was clicked there");
  page.tells("go", { path: "" });
  await until(() => page.last("level").level.path === "", "that the user goes on");
  w.focus(true);
  await new Promise((done) => setTimeout(done, 200));
  assert.equal(page.last("level").level.path, "");
  // the netlist is on the other machine: it comes over the bridge
  w.focus(false);
  w.boxes.splice(0);
  v.press("HSPICE Netlist");
  // (milliseconds: until this window would have taken the file. It looks at it now and then, and
  // leaves it to others for a moment)
  const LOOKED = 1600;
  await new Promise((done) => setTimeout(done, LOOKED));
  assert.deepEqual([fs.existsSync(post), path.basename(w.circuit.state().deck)], [true, "netlist"]);
  w.focus(true);
  const netlists = () =>
    page
      .all("say")
      .filter(({ text }) => /^The netlist that Virtuoso has written is .*tb_chain\.sp$/.test(text))
      .length;
  await until(netlists, "the netlist");
  assert.deepEqual(
    [path.basename(w.circuit.state().deck), fs.existsSync(post), w.boxes],
    ["tb_chain.sp", false, []],
  );
  // the user comes here while hspiceD is still at work, and nobody gets an answer there
  there.lane = "resyncing";
  w.focus(false);
  w.focus(true);
  await until(() => light().is === "stuck", "that it is at work");
  v.press("HSPICE Netlist");
  await new Promise((done) => setTimeout(done, LOOKED));
  assert.deepEqual([fs.existsSync(post), netlists(), w.boxes], [true, 1, []]);
  there.lane = "idle";
  w.focus(false);
  w.focus(true);
  await until(() => netlists() === 2, "the netlist");
  assert.deepEqual([fs.existsSync(post), w.boxes], [false, []]);
});

test("the address of Virtuoso in the settings", async (t) => {
  const { w, run, light, there, place, ssh } = await start(t, { state: ALLOWED });
  await until(() => light() && light().is === "off", "the light");
  assert.deepEqual([light(), ssh.starts()], [{ is: "off", where: undefined }, []]);
  w.set({ [SETTING]: place });
  await run("connect", [CONNECTED, undefined]);
  await until(() => light().is === "on", "the light");
  assert.deepEqual([light(), ssh.starts().length], [on(there), 1]);
  w.set({ [SETTING]: "somewhere" });
  const [[text, buttons]] = await run("connect", [
    /^"somewhere" is not the address of a bridge\. /,
    undefined,
  ]);
  assert.deepEqual(
    [text, buttons],
    [
      '"somewhere" is not the address of a bridge. It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432',
      ["Another Address..."],
    ],
  );
  w.set({ [SETTING]: undefined });
  await run("connect", [OFF, undefined]);
});
