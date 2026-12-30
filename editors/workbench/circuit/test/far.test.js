// The ways to the bridge in Virtuoso, without a window: the protocol, those on this machine, and the one on another machine
const test = require("node:test");
const assert = require("node:assert/strict");
const { spawn } = require("child_process");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { Bridge, known, lastPlace, running, keysFor, isHere, isSame } = require("../bridge");
const { Far, addressIn } = require("../far");
const { Virtuoso } = require("../virtuoso");
const { HERE, THERE, newKey, homeOf, bridgeOf, sshOf } = require("./bridge");
const { until } = require("./window");

// A server that is no bridge: `answer(socket)`
async function serverOf(t, answer, host = HERE) {
  const server = net.createServer({ allowHalfOpen: true }, (socket) => { socket.on("error", () => {}); answer(socket); });
  await new Promise((done) => server.listen(0, host, done));
  t.after(() => server.close());
  return server.address().port;
}
const faultOf = (promise) => promise.then(() => "none", ({ kind, why, message }) => [kind, ...(why ? [why] : []), message]);

// ------------------------------------------------------------------------ one bridge

test("the bridge: it says who it is, runs a line of SKILL, and tells of an error", async (t) => {
  const { key, port, instance, lines } = await bridgeOf(t, { ask(line) { if (line === "bad()") throw new Error('("eval" 0 t nil ("*Error* eval: undefined function" bad))'); return `("${line.length}")`; } }), bridge = new Bridge({ at: { host: HERE, port }, key });
  assert.deepEqual([(await bridge.hello()).daemon_instance, await bridge.run("CwbHere()", 5), lines], [instance, '("9")', ["CwbHere()"]]);
  assert.deepEqual(await faultOf(bridge.run("bad()", 5)), ["skill", '("eval" 0 t nil ("*Error* eval: undefined function" bad))']);
});

test("the bridge: too many are at its door", async (t) => {
  const { key, port, lines } = await bridgeOf(t, { busy: 3 }), bridge = new Bridge({ at: { host: HERE, port }, key });
  assert.deepEqual(await faultOf(bridge.hello()), ["busy", "BusyError: daemon connection limit reached"]); // (it says that to everybody, before it knows who it is)
  bridge.daemon = { instance_bound_requests: 1, daemon_instance: "" };
  assert.deepEqual([(await faultOf(bridge.run("a()", 0)))[0], lines], ["busy", []]);
});

test("the bridge: another user, no bridge, nobody, and nobody who answers", async (t) => {
  const { port } = await bridgeOf(t), hello = (at, time) => faultOf(new Bridge({ at: { host: HERE, port: at }, key: newKey() }).hello(time));
  assert.match((await hello(port)).join(": "), /^token: AuthError: bridge token mismatch/);
  assert.deepEqual(await hello(await serverOf(t, (socket) => socket.end("SSH-2.0-OpenSSH_7.4\r\n"))), ["token", "SH-2.0-OpenSSH_7.4\r\n"]);
  assert.deepEqual(await hello(await serverOf(t, (socket) => socket.end())), ["line", "it closed the line"]);
  assert.deepEqual(await hello(await serverOf(t, () => {}), 100), ["slow", "no answer"]);
  const gone = await bridgeOf(t);
  await gone.close();
  assert.equal((await hello(gone.port))[0], "off");
});

// ------------------------------------------------------------------------ those on this machine

test("the bridges that the files of a user tell of", (t) => {
  const [own, there] = [newKey(), newKey()], { home, write } = homeOf(t, own), env = { VB_REMOTE_SCRATCH_ROOT: path.join(home, "tmp") }, at = (ports) => known({ env, home, user: "me", ports }).map(({ at: { host, port }, place, key, folder, far, on }) => [host, port, place, key === own ? "own" : key === there ? "there" : key, folder, far, on]);
  assert.deepEqual(at(), []);
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port: 65432, work_dir: "/home/me/chip", daemon_endpoint_hostname: "ws7.lab" });
  write(".local/state/virtuoso_bridge/state_lab.json", { mode: "remote", port: 65101, remote_user: "me", daemon_host: "ws9" });
  write(".local/state/virtuoso_bridge/state_old.json", "not even JSON");
  write(".virtuoso-bridge/remote_daemons/me@ws9.json", { token: there });
  write(`tmp/runs/${"a".repeat(32)}.json`, { port: 40001 }); // (each Virtuoso has a file of its own)
  write("tmp/virtuoso_bridge_me/laptop/virtuoso_bridge/virtuoso_setup.il", 'setShellEnvVar("RB_HOST" "127.0.0.1")\nsetShellEnvVar("RB_PORT" "65222")\n'); // (it was started from another computer)
  assert.deepEqual(at([65432, 5000]), [
    [HERE, 65432, "127.0.0.1:65432", "own", "/home/me/chip", undefined, "ws7.lab"], [HERE, 65101, "127.0.0.1:65101", "there", undefined, "ws9", undefined],
    [HERE, 40001, "127.0.0.1:40001", "own", undefined, undefined, undefined], [HERE, 65222, "127.0.0.1:65222", "own", undefined, undefined, undefined], [HERE, 5000, "127.0.0.1:5000", "own", undefined, undefined, undefined],
  ]);
  // the keys for another machine: that of this home, and what the bridge has brought from there. (It takes one of 32 digits, too)
  write(".virtuoso-bridge/bridge_token", "0123456789ABCDEF0123456789abcdef\n");
  assert.deepEqual([keysFor("WS9", { home }), keysFor("ws7", { home })], [["0123456789abcdef0123456789abcdef", there], ["0123456789abcdef0123456789abcdef"]]);
  write(".virtuoso-bridge/bridge_token", "nothing\n");
  assert.deepEqual([keysFor("ws7", { home }), at([5000])], [[], [[HERE, 65101, "127.0.0.1:65101", "there", undefined, "ws9", undefined]]]);
});

test("the bridges among the processes of a user", async (t) => {
  const child = spawn(process.execPath, ["-e", "console.log(1); setTimeout(() => {}, 20000)", "/somewhere/resources/ramic_bridge_daemon_3.py", HERE, "61234"]);
  t.after(() => child.kill());
  await new Promise((done) => child.stdout.once("data", done));
  assert.ok(running().includes(61234));
});

// ------------------------------------------------------------------------ the one on another machine

test("the address of a bridge on another machine", () => {
  const wrong = "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432";
  for (const [text, is] of [
    ["10.1.2.3:65432", { user: undefined, host: "10.1.2.3", port: 65432 }], [" me@ws7.lab-2.example.com:65101 ", { user: "me", host: "ws7.lab-2.example.com", port: 65101 }],
    ["ws7", { wrong }], ["ws7:", { wrong }], [":65432", { wrong }], ["ws7 65432", { wrong }], ["http://ws7:80", { wrong }], ["ws7:0", { wrong: "A port is a number from 1 to 65535" }], ["ws7:65536", { wrong: "A port is a number from 1 to 65535" }],
    ["-oProxyCommand=x:22", { wrong }], ["-l@ws7:22", { wrong }], // (ssh would take that for something else)
  ]) assert.deepEqual(addressIn(text), is, text);
  const { address } = Object.values(os.networkInterfaces()).flat().find(({ family }) => family === "IPv4");
  assert.deepEqual(["localhost", "localhost.localdomain", HERE, address, os.hostname(), `${os.hostname().toUpperCase()}.lab`, THERE, "ws7", `${os.hostname()}2`].map(isHere), [true, true, true, true, true, true, false, false, false]);
  assert.deepEqual([isSame("ws7", "WS7.lab"), isSame("ws7.lab", "ws7"), isSame("ws7.lab", "ws7.fab"), isSame("ws7", "ws70")], [true, true, false, false]);
});

test("another machine: the bridge takes connections from others, and both machines have the same home", async (t) => {
  const key = newKey(), { home } = homeOf(t, key), { port, instance } = await bridgeOf(t, { key, host: THERE }), ssh = sshOf(t, { says: "it is not needed" }), far = new Far(`${THERE}:${port}`, { home }), bridge = await far.find(true);
  assert.deepEqual([bridge.daemon.daemon_instance, bridge.far, bridge.place, bridge.port, await bridge.run("a()", 5), ssh.starts()], [instance, THERE, `${THERE}:${port}`, port, "t", []]);
});

test("another machine: the bridge takes no connections from others: ssh leads to it, and brings the key", async (t) => {
  const { home } = homeOf(t), key = newKey(), there = await bridgeOf(t, { key }), { port } = there, over = homeOf(t, key), ssh = sshOf(t, { home: over.home }), far = new Far(`me@${THERE}:${port}`, { home });
  t.after(() => far.close());
  // (several ask at the same time, and there is one login)
  const [bridge, same] = await Promise.all([far.find(true), far.find(), far.find()]);
  assert.deepEqual([bridge.daemon.daemon_instance, same.daemon.daemon_instance, bridge.far, bridge.place, await bridge.run("a()", 5), ssh.starts().length], [there.instance, there.instance, THERE, `${THERE}:${port}`, "t", 1]);
  const [words] = ssh.starts(), { path: end } = bridge.at;
  assert.deepEqual([words.slice(words.indexOf("-L"), -1), words.includes("BatchMode=yes"), fs.statSync(path.dirname(end)).mode & 0o777], [["-L", `${end}:${HERE}:${port}`, "-l", "me", THERE], true, 0o700]);
  assert.ok(!words.some((word) => /^ControlPath/.test(word))); // (that of the user counts: a line which is open already needs no login)
  // Virtuoso ends, and is started again: the way to it stays
  await there.close();
  assert.deepEqual([await faultOf(far.find()), await faultOf(far.find(true))], [["far", "none", ""], ["far", "none", ""]]);
  const next = await bridgeOf(t, { key, port });
  assert.deepEqual([(await far.find()).daemon.daemon_instance, ssh.starts().length], [next.instance, 1]);
  // it has another key now: the new one is brought when the user wants it
  await next.close();
  const other = newKey(), { instance } = await bridgeOf(t, { key: other, port });
  over.write(".virtuoso-bridge/bridge_token", other);
  assert.deepEqual([(await faultOf(far.find())).slice(0, 2), ssh.starts().length], [["far", "key"], 1]);
  assert.deepEqual([(await far.find(true)).daemon.daemon_instance, ssh.starts().length, fs.existsSync(path.dirname(end))], [instance, 2, false]);
  // the address is not used any more
  const { child, folder } = far.tunnel;
  far.close();
  await until(() => child.exitCode !== null || child.signalCode, "the end of ssh");
  assert.deepEqual([fs.existsSync(folder), (await faultOf(far.find(true))).slice(0, 2), ssh.starts().length], [false, ["far", "closed"], 2]);
});

test("another machine: the line to it breaks", async (t) => {
  const key = newKey(), { port, instance } = await bridgeOf(t, { key }), ssh = sshOf(t, { home: homeOf(t, key).home }), far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  t.after(() => far.close());
  const { child } = (await far.find(true), far.tunnel);
  child.kill();
  await until(() => far.tunnel.is === "over", "the end of ssh");
  assert.deepEqual([(await far.find()).daemon.daemon_instance, ssh.starts().length], [instance, 2]); // (nobody has to do anything for that)
});

test("another machine: the key is all that is missing", async (t) => {
  const key = newKey(), { port, instance } = await bridgeOf(t, { key, host: THERE }), over = homeOf(t, key), ssh = sshOf(t, { home: over.home }), { home } = homeOf(t, newKey()), place = `${THERE}:${port}`;
  // ssh brings it, and is not needed any more
  const far = new Far(place, { home }), bridge = await far.find(true);
  assert.deepEqual([bridge.daemon.daemon_instance, bridge.at.host, far.tunnel, ssh.starts().length, (await far.find()).at.host], [instance, THERE, undefined, 1, THERE]);
  // or the user gives it
  ssh.change({ says: "me@ws7: Permission denied (publickey,password)." });
  const given = new Map(), other = new Far(place, { home, keyOf: async (machine) => given.get(machine) });
  assert.deepEqual(await faultOf(other.find(true)), ["far", "key", ""]);
  given.set(THERE, key);
  assert.equal((await other.find()).daemon.daemon_instance, instance);
  assert.deepEqual((await faultOf(new Far(place, { home, keyOf: () => Promise.reject(new Error("no keyring")) }).find())), ["far", "key", ""]);
});

test("another machine: ssh does not get there", async (t) => {
  const { port, close } = await bridgeOf(t), ssh = sshOf(t, { says: "Authorized users only\nme@ws7: Permission denied (publickey,password)." }), { home } = homeOf(t), far = new Far(`${THERE}:${port}`, { home }), denied = ["far", "closed", "me@ws7: Permission denied (publickey,password)."];
  // it needs the user: so nobody tries it again unasked
  assert.deepEqual([await faultOf(far.find()), await faultOf(far.find()), ssh.starts().length], [denied, denied, 1]);
  assert.deepEqual([await faultOf(far.find(true)), ssh.starts().length], [denied, 2]);
  // but the other way is looked at each time: the bridge can take connections from others now
  await close();
  const { key, instance } = await bridgeOf(t, { port, host: THERE });
  far.key = key;
  assert.deepEqual([(await far.find()).daemon.daemon_instance, ssh.starts().length], [instance, 2]);
  // that machine takes no tunnels
  const last = await bridgeOf(t);
  ssh.change({ says: undefined, forbids: true, home });
  const none = new Far(`${THERE}:${last.port}`, { home });
  t.after(() => none.close());
  assert.deepEqual(await faultOf(none.find(true)), ["far", "closed", "channel 2: open failed: administratively prohibited: open failed"]);
  // there is no ssh
  process.env.PATH = home;
  assert.deepEqual(await faultOf(new Far(`${THERE}:${last.port}`, { home }).find(true)), ["far", "closed", "there is no ssh on this machine"]);
});

test("another machine: it takes no tunnels, so its bridge is opened to others", async (t) => {
  const key = newKey(), { port, close } = await bridgeOf(t, { key }), ssh = sshOf(t, { forbids: true, home: homeOf(t, key).home }), far = new Far(`${THERE}:${port}`, { home: homeOf(t, key).home }), closed = ["far", "closed", "channel 2: open failed: administratively prohibited: open failed"];
  t.after(() => far.close());
  assert.deepEqual([await faultOf(far.find(true)), await faultOf(far.find()), await faultOf(far.find()), ssh.starts().length], [closed, closed, closed, 1]); // (one login is enough to know it)
  await close();
  const { instance } = await bridgeOf(t, { key, port, host: THERE });
  assert.deepEqual([(await far.find()).daemon.daemon_instance, ssh.starts().length], [instance, 1]);
});

test("another machine: its bridge took connections from others, and is not there any more", async (t) => {
  const key = newKey(), { port, close } = await bridgeOf(t, { key, host: THERE }), ssh = sshOf(t, { says: "me@ws7: Permission denied (publickey)." }), { home } = homeOf(t, key), far = new Far(`${THERE}:${port}`, { home });
  await far.find();
  await close();
  assert.deepEqual([await faultOf(far.find()), await faultOf(far.find(true)), ssh.starts().length], [["far", "none", ""], ["far", "none", ""], 2]);
  // it is started again, and takes connections from its own machine alone: ssh leads there
  const { instance } = await bridgeOf(t, { key, port });
  ssh.change({ says: undefined, home });
  t.after(() => far.close());
  assert.equal((await far.find(true)).daemon.daemon_instance, instance);
});

test("another machine: the address is not right", async (t) => {
  const { home } = homeOf(t), ssh = sshOf(t, { says: "ssh: Could not resolve hostname no-machine.invalid: Name or service not known" }), at = (place) => faultOf(new Far(place, { home }).find(true));
  assert.deepEqual(await at("no-machine.invalid:65432"), ["far", "name", ""]);
  ssh.change({ says: "me@10.1.2.3: Permission denied (publickey)." }); // (ssh can know a machine by a name of its own)
  assert.deepEqual(await at("no-machine.invalid:65432"), ["far", "closed", "me@10.1.2.3: Permission denied (publickey)."]);
  const starts = ssh.starts().length;
  assert.deepEqual(await at(`${THERE}:${await serverOf(t, (socket) => socket.end("SSH-2.0-OpenSSH_7.4\r\n"), THERE)}`), ["far", "other", ""]);
  assert.equal(ssh.starts().length, starts);
  assert.deepEqual(await at("ws7"), ["far", "address", "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432"]);
  // nobody is at that port over there
  ssh.change({ says: undefined, home });
  const { port, close } = await bridgeOf(t);
  await close();
  const far = new Far(`${THERE}:${port}`, { home });
  t.after(() => far.close());
  assert.deepEqual(await faultOf(far.find(true)), ["far", "none", ""]);
});

test("another machine: it does not answer", async (t) => {
  let count = 0;
  const { home } = homeOf(t), port = await serverOf(t, () => count++, THERE), ssh = sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" }), far = new Far(`${THERE}:${port}`, { home }), asked = () => [count, ssh.starts().length], silent = ["far", "silent", ""];
  far.patience = 200;
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [1, 1]]);
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [1, 1]]); // (it is not asked again at once, but some time later)
  assert.ok(far.rest > Date.now() + 50000 && far.rest < Date.now() + 61000);
  far.rest = 0;
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [2, 2]]);
});

test("another machine: it did not answer, and the user connects again", async (t) => {
  const key = newKey(), there = await bridgeOf(t, { key, host: THERE }), ssh = sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" }), far = new Far(`${THERE}:${there.port}`, { home: homeOf(t, key).home }), silent = ["far", "silent", ""];
  Object.assign(far, { patience: 200 });
  there.wait = 400;
  assert.deepEqual([await faultOf(far.find()), await faultOf(far.find()), ssh.starts().length], [silent, silent, 1]);
  there.wait = 0;
  assert.deepEqual([(await far.find(true)).own, (await far.find()).own], [there.instance, there.instance]); // (from then on it is there for everybody)
});

test("the address is that of this machine", async (t) => {
  const key = newKey(), { home } = homeOf(t, key), { port, close, instance } = await bridgeOf(t, { key }), ssh = sshOf(t), far = new Far(`${os.hostname()}:${port}`, { home }), bridge = await far.find(true);
  assert.deepEqual([bridge.own, bridge.far, bridge.at.host], [instance, os.hostname(), HERE]); // (a tunnel of the user can lead on from there)
  await close();
  assert.deepEqual([await faultOf(far.find(true)), ssh.starts()], [["far", "none", ""], []]);
  // that tunnel is there, and nobody at its other end
  assert.deepEqual([await faultOf(new Far(`localhost:${await serverOf(t, (socket) => socket.end())}`, { home }).find(true)), ssh.starts()], [["far", "none", ""], []]);
});

// ------------------------------------------------------------------------ all together

test("a Virtuoso here and one on another machine, at the same port", async (t) => {
  const key = newKey(), { home, write } = homeOf(t, key), env = { VB_REMOTE_SCRATCH_ROOT: home }, answer = (name) => (line) => (line.includes("CwbRead") && !line.includes(name) ? '(("state" "absent"))' : '(("state" "shown"))');
  const here = await bridgeOf(t, { key, ask: answer("here") }), there = await bridgeOf(t, { key, host: THERE, port: here.port, ask: answer("there") }), ssh = sshOf(t, { says: "it is not needed" });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env, home, user: "me" }), names = async (isWanted) => { const all = await virtuoso.all(isWanted); return [all.map(({ daemon }) => (daemon.daemon_instance === here.instance ? "here" : "there")), [all.fault.kind, all.fault.why, all.fault.on]]; };
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port: here.port, daemon_endpoint_hostname: os.hostname() });
  assert.deepEqual(await names(), [["here"], ["off", undefined, undefined]]);
  virtuoso.given = new Far(`${THERE}:${here.port}`, { home });
  assert.deepEqual(await names(), [["there", "here"], ["off", undefined, undefined]]);
  // each schematic stays with the Virtuoso that has it, and the one that was used last is the first one
  const [a, b] = ["here", "there"].map((cell) => ({ lib: "l", cell, view: "schematic" }));
  await virtuoso.read(b, [], "hspiceD");
  await virtuoso.read(a, [], "hspiceD");
  assert.deepEqual((await names())[0], ["here", "there"]);
  const count = () => [here, there].map(({ lines }) => lines.filter((line) => line.includes("CwbBack")).length);
  await virtuoso.back(b);
  assert.deepEqual(count(), [0, 1]);
  await virtuoso.back(a);
  assert.deepEqual([count(), ssh.starts()], [[1, 1], []]);
  // the one at the address is gone. What is wrong with it is said, and the one here works
  await there.close();
  assert.deepEqual([await names(), ssh.starts().length], [[["here"], ["far", "none", THERE]], 1]);
  assert.deepEqual([await names(true), ssh.starts().length], [[["here"], ["far", "none", THERE]], 1]); // (nobody has to wait for ssh while there is another one)
  await here.close();
  assert.deepEqual([(await names(true))[0], ssh.starts().length], [[], 2]);
});

test("a schematic is changed in the Virtuoso in which it was read, whatever others there are", async (t) => {
  const key = newKey(), { home, write } = homeOf(t, key), answer = (name) => (line) => (line.includes("CwbRead") && !line.includes(name) ? '(("state" "absent"))' : `(("state" "${name}"))`), sheet = { lib: "l", cell: "there", view: "schematic" };
  const here = await bridgeOf(t, { key, ask: answer("here") }), there = await bridgeOf(t, { key, ask: answer("there") }), ssh = sshOf(t, { home }), far = new Far(`${THERE}:${there.port}`, { home });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" }), back = async () => (await virtuoso.back(sheet)).state;
  t.after(() => far.close());
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port: here.port, daemon_endpoint_hostname: os.hostname() });
  virtuoso.given = far;
  await far.find(true);
  assert.equal((await virtuoso.read(sheet, [], "hspiceD")).state, "there");
  // it takes its time, or the line to it is dead: the user waits for this one, as the one here does not have the schematic
  Object.assign(virtuoso, { patience: 50 });
  there.wait = 200;
  assert.equal(await back(), "there");
  Object.assign(there, { wait: 0 });
  Object.assign(far, { patience: 500 });
  const { child } = far.tunnel;
  child.kill("SIGSTOP");
  t.after(() => child.kill("SIGCONT"));
  assert.deepEqual([await back(), ssh.starts().length], ["there", 2]);
  // it is not there any more. The one here has nothing to do with it
  await there.close();
  assert.deepEqual([(await faultOf(virtuoso.back(sheet))).slice(0, 2), here.lines.filter((line) => line.includes("CwbBack"))], [["far", "none"], []]);
});

test("a schematic is changed in the Virtuoso in which it was read, also when another way leads there now", async (t) => {
  const key = newKey(), { home, write } = homeOf(t, key), there = await bridgeOf(t, { key, host: "0.0.0.0", ask: () => '(("state" "there"))' }), state = ".local/state/virtuoso_bridge/state.json", sheet = { lib: "l", cell: "there", view: "schematic" };
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" });
  write(state, { mode: "remote", port: there.port, remote_user: "me", daemon_host: "ws7" });
  write(".virtuoso-bridge/remote_daemons/me@ws7.json", { token: key });
  virtuoso.given = new Far(`${THERE}:${there.port}`, { home });
  await virtuoso.read(sheet, [], "hspiceD");
  virtuoso.searched = Infinity; // (whoever runs this test can have a bridge among their processes)
  write(state, {});
  assert.equal((await virtuoso.back(sheet)).state, "there");
  virtuoso.given = undefined;
  assert.deepEqual(await faultOf(virtuoso.back(sheet)), ["off", ""]);
});

test("one Virtuoso, to which two ways lead, is there once", async (t) => {
  const key = newKey(), { home, write } = homeOf(t, key), { port, instance } = await bridgeOf(t, { key, host: "0.0.0.0" }), virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" }), all = async () => (await virtuoso.all()).map(({ own, far }) => [own, far]);
  write(".local/state/virtuoso_bridge/state.json", { mode: "remote", port, remote_user: "me", daemon_host: "ws7" }); // (the bridge keeps a tunnel of its own)
  write(".virtuoso-bridge/remote_daemons/me@ws7.json", { token: key });
  virtuoso.given = new Far(`${THERE}:${port}`, { home });
  assert.deepEqual(await all(), [[instance, "ws7"]]);
  // the address is that of this machine, and its files say that Virtuoso itself is here: so it can write into our files
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port, daemon_endpoint_hostname: os.hostname() });
  virtuoso.given = new Far(`localhost:${port}`, { home });
  assert.deepEqual(await all(), [[instance, undefined]]);
});

test("nobody waits long for the one on another machine while there is one here", async (t) => {
  const key = newKey(), { home, write } = homeOf(t, key), { port, instance } = await bridgeOf(t, { key }), virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" });
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port, daemon_endpoint_hostname: os.hostname() });
  let isOver = false;
  virtuoso.given = new Far(`${THERE}:${await serverOf(t, () => {}, THERE)}`, { home });
  virtuoso.patience = 50;
  sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  virtuoso.given.patience = 600;
  const look = virtuoso.all().then((all) => { isOver = true; return all; }); // (the light on the button has the time)
  assert.deepEqual([(await virtuoso.all(true)).map(({ own }) => own), isOver], [[instance], false]);
  assert.deepEqual([(await look).map(({ own }) => own), (await look).fault.why], [[instance], "silent"]);
});

test("what is wrong here, and where the bridge was started the last time", async (t) => {
  const { home, write } = homeOf(t, newKey()), where = { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" }, virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), where), is = async () => { const [, { kind }] = await virtuoso.near(), { on, port } = lastPlace(where) || {}; return [kind, on, port]; }, { port, close } = await bridgeOf(t);
  virtuoso.searched = Infinity; // (whoever runs this test can have a bridge among their processes)
  assert.deepEqual(await is(), ["off", undefined, undefined]);
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port, daemon_endpoint_hostname: "ws7.lab" });
  assert.deepEqual(await is(), ["token", "ws7.lab", port]); // (somebody else has the same port on this machine)
  await close();
  assert.deepEqual(await is(), ["off", "ws7.lab", port]);
  write(".local/state/virtuoso_bridge/state.json", { mode: "local", port, daemon_endpoint_hostname: os.hostname() });
  assert.deepEqual(await is(), ["off", undefined, undefined]);
});
