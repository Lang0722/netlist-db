// The line with which Virtuoso starts this program: it is given to a real shell here, and a script
// stands in for the program.
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { execFileSync } = require("child_process");
const { startLine } = require("../starter");
const { until } = require("./window");

// A program in a folder with that name, which was started with these words
function programIn(t, name, words = []) {
  const own = fs.mkdtempSync(path.join(os.tmpdir(), "starter-"));
  const root = path.join(own, name);
  const said = path.join(root, "said");
  const proc = path.join(own, "proc");
  t.after(() => fs.rmSync(own, { recursive: true, force: true }));
  fs.mkdirSync(path.join(root, "bin"), { recursive: true });
  fs.mkdirSync(path.join(proc, "17"), { recursive: true });
  fs.writeFileSync(path.join(proc, "17/cmdline"), ["/opt/it", ...words, ""].join("\0"));
  fs.writeFileSync(
    path.join(root, "bin/circuit-workbench"),
    '#!/bin/sh\nfor word in "$@"; do echo "$word"; done > "$(dirname "$0")/../new"\necho "libraries: ${LD_LIBRARY_PATH-none}" >> "$(dirname "$0")/../new"\necho "this is not for Virtuoso"\nmv "$(dirname "$0")/../new" "$(dirname "$0")/../said"\n',
    { mode: 0o755 },
  );
  const line = (env) =>
    startLine(path.join(root, "resources/app"), { env: { VSCODE_PID: "17", ...env }, proc });
  return {
    line,
    async run(env, there = {}) {
      fs.rmSync(said, { force: true });
      const printed = execFileSync("/bin/sh", ["-c", line(env)], {
        env: { PATH: process.env.PATH, ...there },
        encoding: "utf8",
      });
      await until(() => fs.existsSync(said), "the program");
      return [printed, fs.readFileSync(said, "utf8").trim().split("\n")];
    },
  };
}

test("the program is started as the one that runs, without what was opened in it", async (t) => {
  const { run } = programIn(t, "it's my $HOME", [
    "--no-sandbox",
    "--user-data-dir",
    "/tmp/a b",
    "--extensions-dir=/tmp/x",
    "--goto",
    "/tmp/a.sp:7",
    "--disable-gpu",
    "/tmp/a.sp",
    "--inspect=0",
    "--new-window",
  ]);
  assert.deepEqual(await run(), [
    "",
    [
      "--reuse-window",
      "--no-sandbox",
      "--user-data-dir=/tmp/a b",
      "--extensions-dir=/tmp/x",
      "--disable-gpu",
      "libraries: none",
    ],
  ]);
});

test("it finds its libraries as it does here, and not those of Virtuoso", async (t) => {
  const { run } = programIn(t, "it");
  const there = { LD_LIBRARY_PATH: "/opt/cadence/lib" };
  assert.deepEqual((await run({}, there))[1], ["--reuse-window", "libraries: none"]);
  assert.deepEqual((await run({ LD_LIBRARY_PATH: "/home/me/my lib" }, there))[1], [
    "--reuse-window",
    "libraries: /home/me/my lib",
  ]);
});

test("an editor without this command, and one whose command line nobody knows", (t) => {
  const { line } = programIn(t, "it");
  assert.equal(startLine("/usr/share/none/resources/app"), "");
  assert.match(
    line({ VSCODE_PID: "18" }),
    /bin\/circuit-workbench --reuse-window >\/dev\/null 2>&1 &$/,
  );
});
