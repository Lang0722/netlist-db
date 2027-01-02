// The ways to the bridge in Virtuoso, without a window: the protocol, those on this machine, and
// the one on another machine
const test = require("node:test");
const assert = require("node:assert/strict");
const { spawn } = require("child_process");
const dns = require("dns");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");
const { Bridge, Fault, known, lastPlace, running, keysFor, isHere, isSame } = require("../bridge");
const { Far, addressIn } = require("../far");
const { Virtuoso } = require("../virtuoso");
const { HERE, THERE, newKey, homeOf, bridgeOf, sshOf } = require("./bridge");
const { until } = require("./window");

// A server that is no bridge: `answer(socket)`
async function serverOf(t, answer, host = HERE) {
  const server = net.createServer({ allowHalfOpen: true }, (socket) => {
    socket.on("error", () => {});
    answer(socket);
  });
  await new Promise((done) => server.listen(0, host, done));
  t.after(() => server.close());
  return server.address().port;
}
// Another way to a port here, as a tunnel is one. `close` ends it. `cuts(all)`: how much it lets
// through of an answer. With `steps` it is a slow one: the answer comes in so many parts, 100 ms
// after each other
async function wayOf(t, port, cuts = (all) => all, steps = 1) {
  const server = net.createServer({ allowHalfOpen: true }, (near) => {
    const far = net.connect({ host: HERE, port, allowHalfOpen: true });
    const parts = [];
    for (const one of [near, far]) {
      one.on("error", () => {
        near.destroy();
        far.destroy();
      });
    }
    near.pipe(far);
    far.on("data", (part) => parts.push(part));
    far.on("end", async () => {
      const all = cuts(Buffer.concat(parts));
      const size = Math.ceil(all.length / steps);
      for (let k = 1; k < steps; k++) {
        near.write(all.subarray((k - 1) * size, k * size));
        await new Promise((done) => setTimeout(done, 100));
      }
      near.end(all.subarray((steps - 1) * size));
    });
  });
  await new Promise((done) => server.listen(0, HERE, done));
  t.after(() => server.close());
  const { port: own } = server.address();
  return {
    port: own,
    place: `${HERE}:${own}`,
    close: () => new Promise((done) => server.close(done)),
  };
}
// The names of the machines that this one knows, `{ name: address }`: nobody is asked for others
function namesOf(t, names) {
  const { lookup } = dns;
  const { lookup: ask } = dns.promises;
  const find = (name) => {
    const address = net.isIP(name) ? name : names[name];
    if (!address) {
      throw Object.assign(new Error(`getaddrinfo ENOTFOUND ${name}`), { code: "ENOTFOUND" });
    }
    return address;
  };
  dns.lookup = (name, ...more) => {
    const done = more.pop();
    try {
      done(null, find(name), 4);
    } catch (e) {
      done(e);
    }
  }; // (options can be between the two)
  dns.promises.lookup = async (name) => [{ address: find(name), family: 4 }];
  t.after(() => {
    dns.lookup = lookup;
    dns.promises.lookup = ask;
  });
}
const faultOf = (promise) =>
  promise.then(
    () => "none",
    ({ kind, why, message }) => [kind, ...(why ? [why] : []), message],
  );

// ------------------------------------------------------------------------ one bridge

test("the bridge: it says who it is, runs a line of SKILL, and tells of an error", async (t) => {
  const { key, port, instance, lines } = await bridgeOf(t, {
    ask(line) {
      if (line === "bad()") {
        throw new Error('("eval" 0 t nil ("*Error* eval: undefined function" bad))');
      }
      return `("${line.length}")`;
    },
  });
  const bridge = new Bridge({ at: { host: HERE, port }, key });
  assert.deepEqual(
    [(await bridge.hello()).daemon_instance, await bridge.run("CwbHere()", 5), lines],
    [instance, '("9")', ["CwbHere()"]],
  );
  assert.deepEqual(await faultOf(bridge.run("bad()", 5)), [
    "skill",
    '("eval" 0 t nil ("*Error* eval: undefined function" bad))',
  ]);
});

test("the bridge: too many are at its door", async (t) => {
  const { key, port, lines } = await bridgeOf(t, { busy: 3 });
  const bridge = new Bridge({ at: { host: HERE, port }, key });
  assert.deepEqual(await faultOf(bridge.hello()), [
    "busy",
    "BusyError: daemon connection limit reached",
  ]); // (it says that to everybody, before it knows who it is)
  bridge.daemon = { instance_bound_requests: 1, daemon_instance: "" };
  assert.deepEqual([(await faultOf(bridge.run("a()", 0)))[0], lines], ["busy", []]);
});

test("the bridge: a line that it has given up, and one that it does not take after that", async (t) => {
  const LATE = "SKILL did not answer within the request timeout";
  const REFUSED = `BusyError: IPC lane is poisoned: ${LATE}; waiting for Virtuoso to answer a resync probe`;
  const says = [LATE, REFUSED];
  const { key, port, lines } = await bridgeOf(t, {
    ask() {
      throw new Error(says.shift());
    },
  });
  const bridge = new Bridge({ at: { host: HERE, port }, key });
  const run = (line) => bridge.run(line, 20).catch(({ kind, isLost }) => [kind, isLost]);
  assert.deepEqual(
    [await run("a()"), await run("b()"), lines],
    [
      ["slow", true],
      ["busy", undefined],
      ["a()", "b()"],
    ],
  );
});

test("the bridge: another user, no bridge, nobody, and nobody who answers", async (t) => {
  const { port } = await bridgeOf(t);
  const hello = (at, patience) =>
    faultOf(new Bridge({ at: { host: HERE, port: at }, key: newKey(), patience }).hello());
  assert.match((await hello(port)).join(": "), /^token: AuthError: bridge token mismatch/);
  assert.deepEqual(
    await hello(await serverOf(t, (socket) => socket.end("SSH-2.0-OpenSSH_7.4\r\n"))),
    ["token", "SH-2.0-OpenSSH_7.4\r\n"],
  );
  assert.deepEqual(await hello(await serverOf(t, (socket) => socket.end())), [
    "line",
    "it closed the line",
  ]);
  assert.deepEqual(await hello(await serverOf(t, () => {}), 100), ["slow", "no answer"]);
  assert.deepEqual(await hello(await serverOf(t, (socket) => socket.write("\x02ab")), 100), [
    "slow",
    "no answer",
  ]); // (it begins, and then nothing comes any more)
  const gone = await bridgeOf(t);
  await gone.close();
  assert.equal((await hello(gone.port))[0], "off");
  // nothing comes back from that machine, not even that it takes no connection: a firewall is in
  // between
  const { kind, code, isLost } = await new Bridge({
    at: {},
    connect: () => new net.Socket(),
    door: 50,
    key: newKey(),
  })
    .hello()
    .catch((e) => e);
  assert.deepEqual([kind, code, isLost], ["line", "ETIMEDOUT", false]);
  // (nobody takes that for one of the connection)
  assert.throws(() => Fault.of(new TypeError("a fault of this program")), TypeError);
});

test("the bridge: a large answer takes its time on a slow line: as long as it comes, it is waited for", async (t) => {
  const { key, port, instance } = await bridgeOf(t);
  const way = await wayOf(t, port, undefined, 9);
  const bridge = new Bridge({ at: { host: HERE, port: way.port }, key, patience: 500 });
  assert.equal((await bridge.hello()).daemon_instance, instance);
});

test("the bridge: the line breaks in the middle of an answer", async (t) => {
  const long = "x".repeat(1000);
  const { key, port, lines } = await bridgeOf(t, { ask: () => long });
  for (const length of [0, 1, 30, 65, 400]) {
    // bytes that come through
    const way = await wayOf(t, port, (all) => (all.includes(long) ? all.subarray(0, length) : all));
    const bridge = new Bridge({ at: { host: HERE, port: way.port }, key });
    await bridge.hello();
    assert.deepEqual(
      await bridge.run("a()", 5).catch(({ kind, isLost }) => [kind, isLost]),
      ["line", true],
      `${length}`,
    ); // (it was run there. It is no wrong key)
  }
  assert.equal(lines.length, 5);
});

test("the bridge: Virtuoso was started anew at the same port", async (t) => {
  const { key, port, close, lines } = await bridgeOf(t);
  const bridge = new Bridge({ at: { host: HERE, port }, key });
  await bridge.hello();
  await close();
  const next = await bridgeOf(t, { key, port });
  assert.deepEqual(
    [await bridge.run("a()", 5), bridge.own, lines, next.lines],
    ["t", next.instance, [], ["a()"]],
  );
});

// ------------------------------------------------------------------------ those on this machine

test("the bridges that the files of a user tell of", (t) => {
  const [own, there] = [newKey(), newKey()];
  const { home, write } = homeOf(t, own);
  const env = { VB_REMOTE_SCRATCH_ROOT: path.join(home, "tmp") };
  const at = (ports) =>
    known({ env, home, user: "me", ports }).map(
      ({ at: { host, port }, place, key, folder, far, on }) => [
        host,
        port,
        place,
        key === own ? "own" : key === there ? "there" : key,
        folder,
        far,
        on,
      ],
    );
  assert.deepEqual(at(), []);
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port: 65432,
    work_dir: "/home/me/chip",
    daemon_endpoint_hostname: "ws7.lab",
  });
  write(".local/state/virtuoso_bridge/state_lab.json", {
    mode: "remote",
    port: 65101,
    remote_user: "me",
    daemon_host: "ws9",
  });
  write(".local/state/virtuoso_bridge/state_old.json", "not even JSON");
  write(".virtuoso-bridge/remote_daemons/me@ws9.json", { token: there });
  // (each Virtuoso has a file of its own)
  write(`tmp/runs/${"a".repeat(32)}.json`, { port: 40001 });
  write(
    "tmp/virtuoso_bridge_me/laptop/virtuoso_bridge/virtuoso_setup.il",
    'setShellEnvVar("RB_HOST" "127.0.0.1")\nsetShellEnvVar("RB_PORT" "65222")\n',
  ); // (it was started from another computer)
  assert.deepEqual(at([65432, 5000]), [
    [HERE, 65432, "127.0.0.1:65432", "own", "/home/me/chip", undefined, "ws7.lab"],
    [HERE, 65101, "127.0.0.1:65101", "there", undefined, "ws9", undefined],
    [HERE, 40001, "127.0.0.1:40001", "own", undefined, undefined, undefined],
    [HERE, 65222, "127.0.0.1:65222", "own", undefined, undefined, undefined],
    [HERE, 5000, "127.0.0.1:5000", "own", undefined, undefined, undefined],
  ]);
  // the keys for another machine: that of this home, and what the bridge has brought from there.
  // (It takes one of 32 digits, too)
  write(".virtuoso-bridge/bridge_token", "0123456789ABCDEF0123456789abcdef\n");
  assert.deepEqual(
    [keysFor("WS9", { home }), keysFor("ws7", { home })],
    [["0123456789abcdef0123456789abcdef", there], ["0123456789abcdef0123456789abcdef"]],
  );
  write(".virtuoso-bridge/bridge_token", "nothing\n");
  assert.deepEqual(
    [keysFor("ws7", { home }), at([5000])],
    [[], [[HERE, 65101, "127.0.0.1:65101", "there", undefined, "ws9", undefined]]],
  );
});

test("the bridge was started on several machines: the last one counts", (t) => {
  const { home, write } = homeOf(t, newKey());
  const where = { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" };
  const state = (name, port, on, at) =>
    write(`.local/state/virtuoso_bridge/state_${name}.json`, {
      mode: "local",
      port,
      daemon_endpoint_hostname: on,
      started_at: at,
    });
  const last = () => {
    const { on, port } = lastPlace(where);
    return [on, port];
  };
  state("a", 1001, "ws3.lab", 1767225600);
  state("b", 1002, "ws7.lab", 1780272000);
  state("c", 1003, os.hostname(), 1790272000);
  assert.deepEqual(last(), ["ws7.lab", 1002]);
  state("a", 1001, "ws3.lab", 1780272001);
  assert.deepEqual(last(), ["ws3.lab", 1001]);
});

test("the bridges among the processes of a user", async (t) => {
  const child = spawn(process.execPath, [
    "-e",
    "console.log(1); setTimeout(() => {}, 20000)",
    "/somewhere/resources/ramic_bridge_daemon_3.py",
    HERE,
    "61234",
  ]);
  t.after(() => child.kill());
  await new Promise((done) => child.stdout.once("data", done));
  assert.ok(running().includes(61234));
});

// ------------------------------------------------------------------------ the one on another
// machine

test("the address of a bridge on another machine", () => {
  const wrong =
    "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432";
  const setting = new RegExp(
    require("../package.json").contributes.configuration.properties["circuit.virtuosoAddress"]
      .pattern,
  );
  for (const [text, is] of [
    ["10.1.2.3:65432", { user: undefined, host: "10.1.2.3", port: 65432 }],
    [
      " me@ws7.lab-2.example.com:65101 ",
      { user: "me", host: "ws7.lab-2.example.com", port: 65101 },
    ],
    ["ws7:65535", { user: undefined, host: "ws7", port: 65535 }],
    ["ws7:9", { user: undefined, host: "ws7", port: 9 }],
    ["ws7:10022", { user: undefined, host: "ws7", port: 10022 }],
    ["ws7", { wrong }],
    ["ws7:", { wrong }],
    [":65432", { wrong }],
    ["ws7 65432", { wrong }],
    ["http://ws7:80", { wrong }],
    ["ws7:0", { wrong: "A port is a number from 1 to 65535" }],
    ["ws7:65536", { wrong: "A port is a number from 1 to 65535" }],
    ["-oProxyCommand=x:22", { wrong }],
    ["-l@ws7:22", { wrong }], // (ssh would take that for something else)
  ]) {
    assert.deepEqual(addressIn(text), is, text);
    // (the page of the settings says the same while it is typed)
    assert.equal(setting.test(text), !is.wrong, text);
  }
  const { address } = Object.values(os.networkInterfaces())
    .flat()
    .find(({ family }) => family === "IPv4");
  assert.deepEqual(
    [
      "localhost",
      "localhost.localdomain",
      HERE,
      address,
      os.hostname(),
      `${os.hostname().toUpperCase()}.lab`,
      THERE,
      "ws7",
      `${os.hostname()}2`,
    ].map(isHere),
    [true, true, true, true, true, true, false, false, false],
  );
  assert.deepEqual(
    [
      isSame("ws7", "WS7.lab"),
      isSame("ws7.lab", "ws7"),
      isSame("ws7.lab", "ws7.fab"),
      isSame("ws7", "ws70"),
    ],
    [true, true, false, false],
  );
});

test("another machine: the bridge takes connections from others, and both machines have the same home", async (t) => {
  const key = newKey();
  const { home } = homeOf(t, key);
  const { port, instance } = await bridgeOf(t, { key, host: THERE });
  const ssh = sshOf(t, { says: "it is not needed" });
  const far = new Far(`${THERE}:${port}`, { home });
  const bridge = await far.find(true);
  assert.deepEqual(
    [
      bridge.daemon.daemon_instance,
      bridge.far,
      bridge.place,
      bridge.port,
      await bridge.run("a()", 5),
      ssh.starts(),
    ],
    [instance, THERE, `${THERE}:${port}`, port, "t", []],
  );
});

test("another machine: the bridge takes no connections from others: ssh leads to it, and brings the key", async (t) => {
  const { home } = homeOf(t);
  const key = newKey();
  const there = await bridgeOf(t, { key });
  const { port } = there;
  const over = homeOf(t, key);
  const ssh = sshOf(t, { home: over.home });
  const far = new Far(`me@${THERE}:${port}`, { home });
  t.after(() => far.close());
  // (several ask at the same time, and there is one login)
  const [bridge, same] = await Promise.all([far.find(true), far.find(), far.find()]);
  assert.deepEqual(
    [
      bridge.daemon.daemon_instance,
      same.daemon.daemon_instance,
      bridge.far,
      bridge.place,
      await bridge.run("a()", 5),
      ssh.starts().length,
    ],
    [there.instance, there.instance, THERE, `${THERE}:${port}`, "t", 1],
  );
  const [words] = ssh.starts();
  const { path: end } = bridge.at;
  assert.deepEqual(
    [
      words.slice(words.indexOf("-L"), -1),
      words.includes("BatchMode=yes"),
      fs.statSync(path.dirname(end)).mode & 0o777,
    ],
    [["-L", `${end}:${HERE}:${port}`, "-l", "me", THERE], true, 0o700],
  );
  // (that of the user counts: a line which is open already needs no login)
  assert.ok(!words.some((word) => /^ControlPath/.test(word)));
  // Virtuoso ends, and is started again: the way to it stays. (Over there each question to nobody
  // is an error in the log of ssh. So it is asked now and then, and when the user is back)
  await there.close();
  assert.deepEqual(
    [await faultOf(far.find()), await faultOf(far.find(true))],
    [
      ["far", "none", ""],
      ["far", "none", ""],
    ],
  );
  const next = await bridgeOf(t, { key, port });
  assert.deepEqual([await faultOf(far.find()), next.hellos], [["far", "none", ""], 0]);
  far.wake();
  assert.deepEqual(
    [(await far.find()).daemon.daemon_instance, ssh.starts().length],
    [next.instance, 1],
  );
  // it has another key now: the new one is brought when the user wants it
  await next.close();
  const other = newKey();
  const { instance } = await bridgeOf(t, { key: other, port });
  over.write(".virtuoso-bridge/bridge_token", other);
  assert.deepEqual(
    [(await faultOf(far.find())).slice(0, 2), ssh.starts().length],
    [["far", "key"], 1],
  );
  assert.deepEqual(
    [
      (await far.find(true)).daemon.daemon_instance,
      ssh.starts().length,
      fs.existsSync(path.dirname(end)),
    ],
    [instance, 2, false],
  );
  // the address is not used any more
  const { child, folder } = far.tunnel;
  far.close();
  await until(() => child.exitCode !== null || child.signalCode, "the end of ssh");
  assert.deepEqual(
    [fs.existsSync(folder), (await faultOf(far.find(true))).slice(0, 2), ssh.starts().length],
    [false, ["far", "closed"], 2],
  );
});

test("another machine: ssh starts without the libraries that this program was started with", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  const names = {
    LD_LIBRARY_PATH: "/none/tools/lib/64bit",
    LD_PRELOAD: "/none/tools/lib/64bit/libcdsOA.so",
  };
  sshOf(t, { home: homeOf(t, key).home });
  t.after(() => {
    far.close();
    for (const name of Object.keys(names)) delete process.env[name];
  });
  Object.assign(process.env, names); // (as in a window that Virtuoso has started)
  assert.equal((await far.find(true)).own, instance);
});

test("another machine: a window of the system asks for the password of a key only when the user waits", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { home: homeOf(t, key).home, isLocked: true });
  const { home } = homeOf(t);
  const keyring = fs.mkdtempSync(path.join(os.tmpdir(), "keyring-"));
  const was = Object.entries({
    SSH_AUTH_SOCK: undefined,
    SSH_ASKPASS: undefined,
    ...process.env,
  }).filter(([name]) => /^SSH_A/.test(name));
  const all = [];
  t.after(() => {
    for (const far of all) far.close();
    for (const [name, value] of was) {
      if (value === undefined) delete process.env[name];
      else process.env[name] = value;
    }
    fs.rmSync(keyring, { recursive: true });
  });
  const next = () => {
    const far = new Far(`${THERE}:${port}`, { home });
    all.push(far);
    return far;
  };
  const denied = ["far", "closed", "me@there: Permission denied (publickey)."];
  Object.assign(process.env, {
    SSH_AUTH_SOCK: path.join(keyring, "ssh"),
    SSH_ASKPASS: "/usr/libexec/openssh/gnome-ssh-askpass",
  }); // (as on CentOS 7)
  // at the start of the program nobody waits, and nothing asks for the password of the key. Then
  // the user connects
  const far = next();
  assert.deepEqual(
    [await faultOf(far.find()), await faultOf(far.find()), (await far.find(true)).own],
    [denied, denied, instance],
  );
  assert.deepEqual(ssh.asks(), [
    ["/bin/false", ".ssh"],
    ["/bin/false", "ssh"],
  ]);
  // the user connects while the program looks
  const other = next();
  assert.deepEqual(
    await Promise.all([faultOf(other.find()), other.find(true).then(({ own }) => own)]),
    [denied, instance],
  );
  // the key is open
  ssh.change({ isLocked: false });
  assert.equal((await next().find()).own, instance);
  // an agent of the user that is not that of the desktop is the same for both
  process.env.SSH_AUTH_SOCK = path.join(keyring, "agent.77");
  assert.equal((await next().find()).own, instance);
  assert.deepEqual(ssh.asks().slice(2), [
    ["/bin/false", ".ssh"],
    ["/bin/false", "ssh"],
    ["/bin/false", ".ssh"],
    ["/bin/false", "agent.77"],
  ]);
});

test("another machine: its bridge has too many at its door: no login is needed for that", async (t) => {
  const key = newKey();
  const { port } = await bridgeOf(t, { key, host: THERE, busy: 1000 });
  const ssh = sshOf(t);
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t, key).home });
  t.after(() => far.close());
  assert.deepEqual([(await faultOf(far.find(true)))[0], ssh.starts()], ["busy", []]);
});

test("another machine: the line to it breaks", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { home: homeOf(t, key).home });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  const found = async () => [(await far.find()).daemon.daemon_instance, ssh.starts().length];
  t.after(() => far.close());
  const { child } = (await far.find(true), far.tunnel);
  child.kill();
  await until(() => far.tunnel.is === "over", "the end of ssh");
  assert.deepEqual(await found(), [instance, 2]); // (nobody has to do anything for that)
  // somebody cleans up the folder in which its end is
  fs.rmSync(far.tunnel.folder, { recursive: true });
  assert.deepEqual(await found(), [instance, 3]);
});

test("another machine: the line to it is dead, and several ask", async (t) => {
  const key = newKey();
  const there = await bridgeOf(t, { key });
  const { port, instance } = there;
  const ssh = sshOf(t, { home: homeOf(t, key).home });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  const pause = (time) => new Promise((done) => setTimeout(done, time));
  const stopped = () => {
    const { child } = far.tunnel;
    child.kill("SIGSTOP");
    t.after(() => child.kill("SIGCONT"));
    return child;
  };
  t.after(() => far.close());
  far.patience = 300;
  const bridge = await far.find(true);
  // what is on its way there comes to its end: it can be a change that Virtuoso makes just now
  there.wait = 500;
  const change = bridge.run("change()", 20);
  await pause(100);
  there.wait = 0;
  const before = stopped();
  const [one, other] = await Promise.all([far.find(true), pause(100).then(() => far.find(true))]);
  assert.deepEqual(
    [one.own, other.own, one.way === bridge.way, ssh.starts().length],
    [instance, instance, false, 2],
  );
  before.kill("SIGCONT");
  assert.equal(await change, "t");
  await until(() => before.exitCode !== null || before.signalCode, "the end of the ssh of before");
  // nobody waits for the first one, and so it leaves the login out. The user who asks meanwhile
  // does not get that answer
  stopped();
  const [unasked, asked] = await Promise.all([
    faultOf(far.find()),
    pause(100).then(() => far.find(true)),
  ]);
  assert.deepEqual(
    [unasked.slice(0, 2), asked.own, ssh.starts().length],
    [["far", "silent"], instance, 3],
  );
});

// The user can have a line of ssh open that all go over. That one goes on when we end, and would
// keep our end of it
test("another machine: a line of the user that is open is told when ours ends", async (t) => {
  const key = newKey();
  const line = "/home/me/my line";
  const { port } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { home: homeOf(t, key).home, line });
  const far = new Far(`me@${THERE}:${port}`, { home: homeOf(t).home });
  const { path: end } = (await far.find(true)).at;
  far.close();
  await until(() => ssh.told().length, "that it is told");
  assert.deepEqual(ssh.told(), [
    [
      "-F",
      "/dev/null",
      "-S",
      line,
      "-O",
      "cancel",
      "-L",
      `${end}:${HERE}:${port}`,
      "-l",
      "me",
      THERE,
    ],
  ]); // (with the settings of the user, the tunnels that these name would end as well)
  // it can have our end already while ours is still coming. It is told as soon as ours has ended,
  // which can still ask for one until then
  const next = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  const looking = faultOf(next.find(true));
  const pause = () => new Promise((done) => setTimeout(done, 300));
  await until(() => next.tunnel, "that ssh is started");
  const { child, is } = next.tunnel;
  assert.equal(is, "coming");
  child.kill("SIGSTOP");
  next.close();
  await Promise.all([looking, pause()]);
  assert.equal(ssh.told().length, 1);
  child.kill("SIGCONT");
  await until(() => ssh.told().length > 1, "that it is told");
  // there is none
  ssh.change({ line: undefined });
  const last = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  await last.find(true);
  last.close();
  await pause();
  assert.equal(ssh.told().length, 2); // (and the others were told once)
});

// (one that goes over such a line and is ended from outside can take the line with it: that of
// CentOS 7 does)
test("another machine: ssh ends by itself, and is ended when it hangs, also when this program is gone", async (t) => {
  const key = newKey();
  const { port } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { home: homeOf(t, key).home });
  const { home } = homeOf(t);
  const farOf = () => new Far(`${THERE}:${port}`, { home });
  const endOf = (child) =>
    new Promise((done) => child.on("exit", (code, signal) => done(signal || code)));
  const well = farOf();
  const { child } = (await well.find(true), well.tunnel);
  const end = endOf(child);
  well.close();
  assert.equal(await end, 0);
  ssh.change({ hangs: true });
  const far = farOf();
  const looking = faultOf(far.find(true));
  const isThere = (pid) => {
    try {
      return Boolean(fs.readFileSync(`/proc/${pid}/cmdline`, "utf8"));
    } catch {
      return false;
    }
  };
  await until(() => far.tunnel, "that ssh is started");
  const last = endOf(far.tunnel.child);
  const begin = Date.now();
  far.close();
  // (nobody waits for that)
  assert.deepEqual([(await looking)[0], Date.now() - begin < 1000], ["far", true]);
  const program = spawn(
    process.execPath,
    [
      "-e",
      `const { Far } = require(${JSON.stringify(require.resolve("../far"))}), far = new Far("${THERE}:${port}", { home: ${JSON.stringify(home)} });
    far.find(true).catch(() => {});
    setInterval(() => { if (!far.tunnel) return; process.stdout.write(String(far.tunnel.child.pid)); far.close(); process.exit(0); }, 10);`,
    ],
    { stdio: ["ignore", "pipe", "inherit"] },
  );
  let pid = "";
  program.stdout.on("data", (part) => (pid += part));
  await endOf(program);
  assert.ok(isThere(pid));
  await until(() => !isThere(pid), "the end of the one whose program is gone", 9000);
  assert.equal(await last, "SIGTERM");
});

test("another machine: ssh gets there, but makes no tunnel", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key });
  const FAILED = "Could not request local forwarding.";
  const ssh = sshOf(t, {
    home: homeOf(t, key).home,
    greets: "Authorized users only",
    lacks: FAILED,
  });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  const closed = (said) => ["far", "closed", said];
  t.after(() => far.close());
  assert.deepEqual(
    [await faultOf(far.find(true)), await faultOf(far.find()), ssh.starts().length],
    [closed(FAILED), closed(FAILED), 1],
  ); // (it needs the user)
  ssh.change({ lacks: `unix_listener: cannot bind to path: No such file or directory\n${FAILED}` });
  assert.deepEqual(
    await faultOf(far.find(true)),
    closed("unix_listener: cannot bind to path: No such file or directory"),
  );
  ssh.change({ lacks: "" });
  assert.deepEqual(await faultOf(far.find(true)), closed("it made no tunnel"));
  ssh.change({ lacks: undefined });
  assert.deepEqual([(await far.find(true)).own, ssh.starts().length], [instance, 4]);
  // what the settings of the user say of tunnels does not count for ours
  assert.deepEqual(
    ["ClearAllForwardings=no", "ExitOnForwardFailure=no"].filter(
      (one) => !ssh.starts()[0].includes(one),
    ),
    [],
  );
});

test("another machine: how it greets everybody is no error", async (t) => {
  const key = newKey();
  const there = await bridgeOf(t, { key });
  const { port } = there;
  const ssh = sshOf(t, {
    home: homeOf(t, key).home,
    greets: "Unauthorized access is prohibited!\nno local forwarding for guests",
  });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t).home });
  t.after(() => far.close());
  await there.close();
  assert.deepEqual(await faultOf(far.find(true)), ["far", "none", ""]);
  const { instance } = await bridgeOf(t, { key, port });
  far.wake();
  assert.deepEqual([(await far.find()).own, ssh.starts().length], [instance, 1]);
});

test("another machine that has our name", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { home: homeOf(t, key).home });
  const name = `${os.hostname()}.other-site.example`;
  const names = {};
  const at = async (address) => {
    names[name] = address;
    const far = new Far(`${name}:${port}`, { home: homeOf(t, key).home });
    t.after(() => far.close());
    return [(await far.find(true)).own, far.isHere, far.direct.at.host, ssh.starts().length];
  };
  namesOf(t, names);
  assert.deepEqual(await at("127.0.1.1"), [instance, true, HERE, 0]);
  // (nobody knows its address: then the name counts)
  assert.deepEqual(await at(undefined), [instance, true, HERE, 0]);
  names[name] = THERE; // (that is where the direct way leads then: nobody listens there)
  const far = new Far(`${name}:${port}`, { home: homeOf(t, key).home });
  t.after(() => far.close());
  dns.promises.lookup = async () => [{ address: "10.9.8.7", family: 4 }];
  assert.deepEqual(
    [(await far.find(true)).own, far.isHere, far.direct.at.host, ssh.starts().length],
    [instance, false, name, 1],
  );
});

test("another machine: the key is all that is missing", async (t) => {
  const key = newKey();
  const { port, instance } = await bridgeOf(t, { key, host: THERE });
  const over = homeOf(t, key);
  const ssh = sshOf(t, { home: over.home });
  const { home } = homeOf(t, newKey());
  const place = `${THERE}:${port}`;
  // ssh brings it, and is not needed any more
  const far = new Far(place, { home });
  const bridge = await far.find(true);
  assert.deepEqual(
    [
      bridge.daemon.daemon_instance,
      bridge.at.host,
      far.tunnel,
      ssh.starts().length,
      (await far.find()).at.host,
    ],
    [instance, THERE, undefined, 1, THERE],
  );
  // or the user gives it
  ssh.change({ says: "me@ws7: Permission denied (publickey,password)." });
  const given = new Map();
  const other = new Far(place, { home, keysOf: async (at) => given.get(at.host) || [] });
  assert.deepEqual(await faultOf(other.find(true)), ["far", "key", ""]);
  given.set(THERE, [newKey(), key]);
  assert.equal((await other.find()).daemon.daemon_instance, instance);
  assert.deepEqual(
    await faultOf(
      new Far(place, { home, keysOf: () => Promise.reject(new Error("no keyring")) }).find(),
    ),
    ["far", "key", ""],
  );
});

test("another machine: ssh does not get there", async (t) => {
  const { port, close } = await bridgeOf(t);
  const ssh = sshOf(t, {
    says: "Authorized users only\nme@ws7: Permission denied (publickey,password).",
  });
  const { home } = homeOf(t);
  const far = new Far(`${THERE}:${port}`, { home });
  const denied = ["far", "closed", "me@ws7: Permission denied (publickey,password)."];
  // it needs the user: so nobody tries it again unasked
  assert.deepEqual(
    [await faultOf(far.find()), await faultOf(far.find()), ssh.starts().length],
    [denied, denied, 1],
  );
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
  assert.deepEqual(await faultOf(none.find(true)), [
    "far",
    "closed",
    "channel 2: open failed: administratively prohibited: open failed",
  ]);
  // there is no ssh
  process.env.PATH = home;
  assert.deepEqual(await faultOf(new Far(`${THERE}:${last.port}`, { home }).find(true)), [
    "far",
    "closed",
    "there is no ssh on this machine",
  ]);
});

test("another machine: it takes no tunnels, so its bridge is opened to others", async (t) => {
  const key = newKey();
  const { port, close } = await bridgeOf(t, { key });
  const ssh = sshOf(t, { forbids: true, home: homeOf(t, key).home });
  const far = new Far(`${THERE}:${port}`, { home: homeOf(t, key).home });
  const closed = [
    "far",
    "closed",
    "channel 2: open failed: administratively prohibited: open failed",
  ];
  t.after(() => far.close());
  assert.deepEqual(
    [
      await faultOf(far.find(true)),
      await faultOf(far.find()),
      await faultOf(far.find()),
      ssh.starts().length,
    ],
    [closed, closed, closed, 1],
  ); // (one login is enough to know it)
  await close();
  const { instance } = await bridgeOf(t, { key, port, host: THERE });
  assert.deepEqual([(await far.find()).daemon.daemon_instance, ssh.starts().length], [instance, 1]);
});

test("another machine: its bridge took connections from others, and is not there any more", async (t) => {
  const key = newKey();
  const { port, close } = await bridgeOf(t, { key, host: THERE });
  const ssh = sshOf(t, { says: "me@ws7: Permission denied (publickey)." });
  const { home } = homeOf(t, key);
  const far = new Far(`${THERE}:${port}`, { home });
  await far.find();
  await close();
  assert.deepEqual(
    [await faultOf(far.find()), await faultOf(far.find(true)), ssh.starts().length],
    [["far", "none", ""], ["far", "none", ""], 2],
  );
  // it is started again, and takes connections from its own machine alone: ssh leads there
  const { instance } = await bridgeOf(t, { key, port });
  ssh.change({ says: undefined, home });
  t.after(() => far.close());
  assert.equal((await far.find(true)).daemon.daemon_instance, instance);
});

test("another machine: its bridge takes connections from others, and the network is away for a moment", async (t) => {
  const key = newKey();
  const { port, close } = await bridgeOf(t, { key, host: THERE });
  const ssh = sshOf(t);
  const { home } = homeOf(t, key);
  const far = new Far(`${THERE}:${port}`, { home });
  await far.find();
  await close();
  for (const says of [
    "ssh: Could not resolve hostname ws7: Temporary failure in name resolution",
    "ssh: connect to host ws7 port 22: No route to host",
  ]) {
    ssh.change({ says });
    // (that is no sign that Virtuoso has ended)
    assert.deepEqual(await faultOf(far.find(true)), ["far", "closed", says]);
  }
  // it is there again: nobody has to do anything for that, or to wait until ssh is tried once more
  assert.deepEqual(
    [(await faultOf(far.find())).slice(0, 2), ssh.starts().length],
    [["far", "closed"], 2],
  );
  const { instance } = await bridgeOf(t, { key, port, host: THERE });
  assert.deepEqual([(await far.find()).own, ssh.starts().length], [instance, 2]);
  // no ssh runs there, but the machine is there: so the bridge is not
  ssh.change({ says: `ssh: connect to host ${THERE} port 22: Connection refused` });
  const other = await bridgeOf(t, { key, host: THERE });
  const one = new Far(`${THERE}:${other.port}`, { home });
  await one.find();
  await other.close();
  assert.deepEqual(await faultOf(one.find(true)), ["far", "none", ""]);
});

test("another machine: the address is not right", async (t) => {
  const { home } = homeOf(t);
  const ssh = sshOf(t, {
    says: "ssh: Could not resolve hostname no-machine.invalid: Name or service not known",
  });
  const at = (place) => faultOf(new Far(place, { home }).find(true));
  namesOf(t, {});
  assert.deepEqual(await at("no-machine.invalid:65432"), ["far", "name", ""]);
  // (ssh can know a machine by a name of its own)
  ssh.change({ says: "me@10.1.2.3: Permission denied (publickey)." });
  assert.deepEqual(await at("no-machine.invalid:65432"), [
    "far",
    "closed",
    "me@10.1.2.3: Permission denied (publickey).",
  ]);
  const starts = ssh.starts().length;
  assert.deepEqual(
    await at(
      `${THERE}:${await serverOf(t, (socket) => socket.end("SSH-2.0-OpenSSH_7.4\r\n"), THERE)}`,
    ),
    ["far", "other", ""],
  );
  assert.equal(ssh.starts().length, starts);
  assert.deepEqual(await at("ws7"), [
    "far",
    "address",
    "It is the name or the IP address of a machine, a colon, and the port, as in 10.1.2.3:65432",
  ]);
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
  const { home } = homeOf(t);
  const port = await serverOf(t, () => count++, THERE);
  const ssh = sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  const far = new Far(`${THERE}:${port}`, { home });
  const asked = () => [count, ssh.starts().length];
  const silent = ["far", "silent", ""];
  far.patience = 200;
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [1, 1]]);
  // (it is not asked again at once, but some time later)
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [1, 1]]);
  assert.ok(far.rest > Date.now() + 50000 && far.rest < Date.now() + 61000);
  far.rest = far.trouble.until = 0;
  assert.deepEqual([await faultOf(far.find()), asked()], [silent, [2, 2]]);
});

test("another machine: it did not answer, and the user connects again", async (t) => {
  const key = newKey();
  const there = await bridgeOf(t, { key, host: THERE });
  const ssh = sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  const far = new Far(`${THERE}:${there.port}`, { home: homeOf(t, key).home });
  const silent = ["far", "silent", ""];
  Object.assign(far, { patience: 200 });
  there.wait = 400;
  assert.deepEqual(
    [await faultOf(far.find()), await faultOf(far.find()), ssh.starts().length],
    [silent, silent, 1],
  );
  there.wait = 0;
  assert.deepEqual(
    [(await far.find(true)).own, (await far.find()).own],
    [there.instance, there.instance],
  ); // (from then on it is there for everybody)
});

test("the address is that of this machine", async (t) => {
  const key = newKey();
  const { home } = homeOf(t, key);
  const { port, close, instance } = await bridgeOf(t, { key });
  const ssh = sshOf(t);
  const far = new Far(`${os.hostname()}:${port}`, { home });
  const bridge = await far.find(true);
  // (a tunnel of the user can lead on from there)
  assert.deepEqual([bridge.own, bridge.far, bridge.at.host], [instance, os.hostname(), HERE]);
  await close();
  assert.deepEqual([await faultOf(far.find(true)), ssh.starts()], [["far", "none", ""], []]);
  // that tunnel is there, and nobody at its other end
  assert.deepEqual(
    [
      await faultOf(
        new Far(`localhost:${await serverOf(t, (socket) => socket.end())}`, { home }).find(true),
      ),
      ssh.starts(),
    ],
    [["far", "none", ""], []],
  );
});

// ------------------------------------------------------------------------ all together

test("a Virtuoso here and one on another machine, at the same port", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const env = { VB_REMOTE_SCRATCH_ROOT: home };
  const answer = (name) => (line) =>
    line.includes("CwbRead") && !line.includes(name)
      ? '(("state" "absent"))'
      : '(("state" "shown"))';
  const here = await bridgeOf(t, { key, ask: answer("here") });
  const there = await bridgeOf(t, { key, host: THERE, port: here.port, ask: answer("there") });
  const ssh = sshOf(t, { says: "it is not needed" });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), { env, home, user: "me" });
  const names = async (isWanted) => {
    const all = await virtuoso.all(isWanted);
    return [
      all.map(({ daemon }) => (daemon.daemon_instance === here.instance ? "here" : "there")),
      [all.fault.kind, all.fault.why, all.fault.on],
    ];
  };
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port: here.port,
    daemon_endpoint_hostname: os.hostname(),
  });
  assert.deepEqual(await names(), [["here"], ["off", undefined, undefined]]);
  virtuoso.given = new Far(`${THERE}:${here.port}`, { home });
  assert.deepEqual(await names(), [
    ["there", "here"],
    ["off", undefined, undefined],
  ]);
  // each schematic stays with the Virtuoso that has it, and the one that was used last is the first
  // one
  const [a, b] = ["here", "there"].map((cell) => ({ lib: "l", cell, view: "schematic" }));
  await virtuoso.read(b, [], "hspiceD");
  await virtuoso.read(a, [], "hspiceD");
  assert.deepEqual((await names())[0], ["here", "there"]);
  const count = () =>
    [here, there].map(({ lines }) => lines.filter((line) => line.includes("CwbBack")).length);
  await virtuoso.back(b);
  assert.deepEqual(count(), [0, 1]);
  await virtuoso.back(a);
  assert.deepEqual([count(), ssh.starts()], [[1, 1], []]);
  // the one at the address is gone. What is wrong with it is said, and the one here works
  await there.close();
  assert.deepEqual([await names(), ssh.starts().length], [[["here"], ["far", "none", THERE]], 1]);
  assert.deepEqual(
    [await names(true), ssh.starts().length],
    [[["here"], ["far", "none", THERE]], 1],
  ); // (nobody has to wait for ssh while there is another one)
  await here.close();
  assert.deepEqual([(await names(true))[0], ssh.starts().length], [[], 2]);
});

test("a schematic is changed in the Virtuoso in which it was read, whatever others there are", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const answer = (name) => (line) =>
    line.includes("CwbRead") && !line.includes(name)
      ? '(("state" "absent"))'
      : `(("state" "${name}"))`;
  const sheet = { lib: "l", cell: "there", view: "schematic" };
  const here = await bridgeOf(t, { key, ask: answer("here") });
  const there = await bridgeOf(t, { key, ask: answer("there") });
  const ssh = sshOf(t, { home });
  const far = new Far(`${THERE}:${there.port}`, { home });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  const back = async () => (await virtuoso.back(sheet)).state;
  t.after(() => far.close());
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port: here.port,
    daemon_endpoint_hostname: os.hostname(),
  });
  virtuoso.given = far;
  await far.find(true);
  assert.equal((await virtuoso.read(sheet, [], "hspiceD")).state, "there");
  // it takes its time, or the line to it is dead, which nobody sees: the user waits for this one,
  // as the one here does not have the schematic
  const [bridge] = virtuoso.homes.values();
  Object.assign(virtuoso, { patience: 50 });
  there.wait = 200;
  assert.equal(await back(), "there");
  Object.assign(there, { wait: 0 });
  for (const one of [far, bridge]) one.patience = 500;
  bridge.heard = 0;
  const { child } = far.tunnel;
  child.kill("SIGSTOP");
  t.after(() => child.kill("SIGCONT"));
  assert.deepEqual([await back(), ssh.starts().length], ["there", 2]);
  // it is not there any more. The one here has nothing to do with it
  await there.close();
  assert.deepEqual(
    [
      (await faultOf(virtuoso.back(sheet))).slice(0, 2),
      here.lines.filter((line) => line.includes("CwbBack")),
    ],
    [["far", "none"], []],
  );
});

test("a schematic is changed in the Virtuoso in which it was read, also when another way leads there now", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const there = await bridgeOf(t, { key, host: "0.0.0.0", ask: () => '(("state" "there"))' });
  const way = await wayOf(t, there.port);
  const sheet = { lib: "l", cell: "there", view: "schematic" };
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  virtuoso.searched = Infinity; // (whoever runs this test can have a bridge among their processes)
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "remote",
    port: way.port,
    remote_user: "me",
    daemon_host: "ws7",
  }); // (a tunnel of the bridge itself)
  write(".virtuoso-bridge/remote_daemons/me@ws7.json", { token: key });
  await virtuoso.read(sheet, [], "hspiceD");
  const [bridge] = virtuoso.homes.values();
  // that one ends. The address leads there, too
  virtuoso.given = new Far(`${THERE}:${there.port}`, { home });
  await way.close();
  assert.deepEqual(
    [bridge.far, (await virtuoso.back(sheet)).state, bridge.far, bridge.port],
    ["ws7", "there", THERE, there.port],
  );
  // and now none does. As long as the bridge should keep a way, that is no sign that Virtuoso has
  // ended
  await there.close();
  assert.deepEqual((await faultOf(virtuoso.back(sheet))).slice(0, 2), ["far", "none"]);
  Object.assign(bridge, { place: way.place, port: way.port, far: "ws7" });
  assert.deepEqual((await faultOf(virtuoso.back(sheet))).slice(0, 2), ["far", "tunnel"]);
  write(".local/state/virtuoso_bridge/state.json", {});
  virtuoso.given = undefined;
  assert.deepEqual(await faultOf(virtuoso.back(sheet)), ["off", ""]);
});

test("a schematic is looked for in each Virtuoso, and nobody says too early that none has it", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const asked = ({ lines }) => lines.filter((line) => line.includes("CwbJump")).length;
  const answer = (cell) => (line) =>
    line.includes(cell) ? '(("state" "shown"))' : '(("state" "absent") ("libs" ("l")))';
  const here = await bridgeOf(t, { key, ask: answer('"here"') });
  const there = await bridgeOf(t, { key, host: THERE, ask: answer('"there"') });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  const jump = async (cell) => {
    const { state, unreached } = await virtuoso.jump({ lib: "l", cell });
    return [state, unreached && unreached.why];
  };
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port: here.port,
    daemon_endpoint_hostname: os.hostname(),
  });
  virtuoso.given = new Far(`${THERE}:${there.port}`, { home });
  t.after(() => virtuoso.given.close());
  // the one here is there at once, and has it not. The other one takes its time
  virtuoso.patience = 50;
  there.wait = 300;
  assert.deepEqual([await jump("there"), asked(here), asked(there)], [["shown", undefined], 1, 1]);
  there.wait = 0;
  assert.deepEqual(
    [await jump("nowhere"), asked(here), asked(there)],
    [["absent", undefined], 2, 2],
  );
  // a dialog is open in one of them, which was used last: the others come first, and it is asked
  // only when none of them has it
  there.lane = "modal";
  assert.deepEqual([await jump("here"), asked(here), asked(there)], [["shown", undefined], 3, 2]);
  assert.deepEqual([await jump("there"), asked(here), asked(there)], [["shown", undefined], 4, 3]);
  // it does not answer any more
  await there.close();
  sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  assert.deepEqual(
    [await jump("there"), await jump("here")],
    [
      ["absent", "closed"],
      ["shown", undefined],
    ],
  );
});

test("the way breaks while a netlist comes, or before it is known what became of a change", async (t) => {
  const key = newKey();
  const { home } = homeOf(t, key);
  const sheet = { lib: "l", cell: "c", view: "schematic" };
  const breaks = [];
  const there = await bridgeOf(t, {
    key,
    ask(line) {
      if (breaks.length && line.includes(breaks[0])) {
        breaks.shift();
        far.tunnel.child.kill("SIGKILL");
      }
      return line.includes("CwbPart")
        ? `(("text" "${line.match(/" (\d+) \d+\)/)[1]}"))`
        : '(("state" "changed"))';
    },
  });
  const ssh = sshOf(t, { home });
  const far = new Far(`${THERE}:${there.port}`, { home: homeOf(t).home });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home: homeOf(t).home,
    user: "me",
  });
  const count = (name) => there.lines.filter((line) => line.includes(name)).length;
  t.after(() => far.close());
  // (whoever runs this test can have a bridge among their processes)
  Object.assign(virtuoso, { given: far, searched: Infinity });
  await virtuoso.read(sheet, [], "hspiceD");
  // a part of a netlist is asked for once more
  const bridge = await far.find(true);
  const at = [];
  breaks.push("CwbPart");
  for (const from of [0, 5000, 9000]) at.push((await virtuoso.part(bridge, "netlist", from)).text);
  assert.deepEqual([at, count("CwbPart"), ssh.starts().length], [["0", "5000", "9000"], 4, 2]);
  // a change is not
  breaks.push("CwbChange");
  const { kind, isLost } = await virtuoso.change(sheet, [], []).catch((e) => e);
  assert.deepEqual([kind, isLost, count("CwbChange")], ["line", true, 1]);
  // (another line leads there)
  assert.deepEqual([(await virtuoso.keep(sheet)).state, ssh.starts().length], ["changed", 3]);
});

test("a netlist comes in large parts where a line of ssh brings them, whoever has opened it, and in small ones without that", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const ask = () => "nil";
  const closed = await bridgeOf(t, { key, ask });
  const open = await bridgeOf(t, { key, ask, host: THERE });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  const size = async (bridge, { lines }) => {
    await virtuoso.part(bridge, "netlist", 0);
    return +lines.at(-1).match(/\("netlist" 0 (\d+)\)/)[1];
  };
  const by = async (text, there) => {
    const far = new Far(text, { home });
    t.after(() => far.close());
    return size(await far.find(true), there);
  };
  sshOf(t, { home });
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "remote",
    port: closed.port,
    remote_user: "me",
    daemon_host: "ws7",
  });
  write(".virtuoso-bridge/remote_daemons/me@ws7.json", { token: key });
  // a tunnel of ours, one of the bridge itself, and one of the user
  assert.deepEqual(
    [
      await by(`${THERE}:${closed.port}`, closed),
      await size((await virtuoso.all(true))[0], closed),
      await by(`localhost:${closed.port}`, closed),
    ],
    [1000000, 1000000, 1000000],
  );
  assert.equal(await by(`${THERE}:${open.port}`, open), 200000);
});

test("several schematics that are not saved: Virtuoso is asked once", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const sheets = ["a", "b", "c"].map((cell) => ({ lib: "l", cell, view: "schematic" }));
  const { port, lines, ...there } = await bridgeOf(t, {
    key,
    ask: (line) =>
      line.includes("CwbStates")
        ? '(("states" ((t t t 1) (t t nil 2) (nil nil nil 3))))'
        : '(("state" "read"))',
  });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: os.hostname(),
  });
  for (const sheet of sheets) await virtuoso.read(sheet, [], "hspiceD");
  lines.splice(0);
  assert.deepEqual(await virtuoso.states(sheets), [
    { isOpen: true, isEdited: true, isOurs: true, saved: 1 },
    { isOpen: true, isEdited: true, isOurs: null, saved: 2 },
    { isOpen: null, isEdited: null, isOurs: null, saved: 3 },
  ]);
  assert.deepEqual([lines.length, there.instance.length], [1, 32]);
});

test("one Virtuoso, to which two ways lead, is there once", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const { port, instance } = await bridgeOf(t, { key, host: "0.0.0.0" });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  const all = async () => (await virtuoso.all()).map(({ own, far }) => [own, far]);
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "remote",
    port,
    remote_user: "me",
    daemon_host: "ws7",
  }); // (the bridge keeps a tunnel of its own)
  write(".virtuoso-bridge/remote_daemons/me@ws7.json", { token: key });
  virtuoso.given = new Far(`${THERE}:${port}`, { home });
  assert.deepEqual(await all(), [[instance, "ws7"]]);
  // the address is that of this machine, and its files say that Virtuoso itself is here: so it can
  // write into our files
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: os.hostname(),
  });
  virtuoso.given = new Far(`localhost:${port}`, { home });
  assert.deepEqual(await all(), [[instance, undefined]]);
});

test("the user waits once for a machine that says nothing, and not at each step", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const { port, instance } = await bridgeOf(t, { key });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  const began = Date.now();
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: os.hostname(),
  });
  virtuoso.given = new Far(`${THERE}:${await serverOf(t, () => {}, THERE)}`, { home });
  Object.assign(virtuoso, { patience: 500 });
  virtuoso.given.patience = 2000;
  const ssh = sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  for (let k = 0; k < 4; k++) {
    assert.deepEqual(
      (await virtuoso.all(true)).map(({ own }) => own),
      [instance],
    );
  }
  // (500, and three times 100)
  assert.ok(Date.now() - began < 1500 && !ssh.starts().length, `${Date.now() - began} ms`);
});

test("nobody waits long for the one on another machine while there is one here", async (t) => {
  const key = newKey();
  const { home, write } = homeOf(t, key);
  const { port, instance } = await bridgeOf(t, { key });
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), {
    env: { VB_REMOTE_SCRATCH_ROOT: home },
    home,
    user: "me",
  });
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: os.hostname(),
  });
  let isOver = false;
  virtuoso.given = new Far(`${THERE}:${await serverOf(t, () => {}, THERE)}`, { home });
  virtuoso.patience = 50;
  sshOf(t, { says: "ssh: connect to host 127.0.0.2 port 22: Connection timed out" });
  virtuoso.given.patience = 600;
  const look = virtuoso.all().then((all) => {
    isOver = true;
    return all;
  }); // (the light on the button has the time)
  assert.deepEqual([(await virtuoso.all(true)).map(({ own }) => own), isOver], [[instance], false]);
  assert.deepEqual(
    [(await look).map(({ own }) => own), (await look).fault.why],
    [[instance], "silent"],
  );
});

test("what is wrong here, and where the bridge was started the last time", async (t) => {
  const { home, write } = homeOf(t, newKey());
  const where = { env: { VB_REMOTE_SCRATCH_ROOT: home }, home, user: "me" };
  const virtuoso = new Virtuoso(path.join(__dirname, "../virtuoso.il"), where);
  const is = async () => {
    const [, { kind }] = await virtuoso.near();
    const { on, port } = lastPlace(where) || {};
    return [kind, on, port];
  };
  const { port, close } = await bridgeOf(t);
  virtuoso.searched = Infinity; // (whoever runs this test can have a bridge among their processes)
  assert.deepEqual(await is(), ["off", undefined, undefined]);
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: "ws7.lab",
  });
  // (somebody else has the same port on this machine)
  assert.deepEqual(await is(), ["token", "ws7.lab", port]);
  await close();
  assert.deepEqual(await is(), ["off", "ws7.lab", port]);
  write(".local/state/virtuoso_bridge/state.json", {
    mode: "local",
    port,
    daemon_endpoint_hostname: os.hostname(),
  });
  assert.deepEqual(await is(), ["off", undefined, undefined]);
});
