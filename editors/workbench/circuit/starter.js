// How this program is started, as a line for the shell. Virtuoso does it when it has written a
// netlist and no window is there that would open it (virtuoso.il, CwbOver).
const fs = require("fs");
const path = require("path");

// Of the command line with which it runs now: what it needs to come up on this machine, and as the
// same program with the same settings. The rest is about what was opened
const ALONE =
  /^--(no-sandbox|disable-(chromium-sandbox|gpu|gpu-sandbox|gpu-compositing|software-rasterizer|dev-shm-usage))$/;
const WITH =
  /^--(user-data-dir|extensions-dir|force-device-scale-factor|ozone-platform|ozone-platform-hint)(=|$)/;
function flagsIn(words) {
  const flags = [];
  for (let k = 0; k < words.length; k++) {
    if (ALONE.test(words[k])) flags.push(words[k]);
    else if (WITH.test(words[k])) {
      flags.push(words[k].includes("=") ? words[k] : `${words[k]}=${words[++k]}`);
    }
  }
  return flags;
}
const inShell = (word) =>
  /^[\w./:=@%+-]+$/.test(word) ? word : `'${word.replace(/'/g, "'\\''")}'`;

// `root`: the folder of the program with its own files (vscode.env.appRoot). "": it has no command
// to start it, as an unmodified VS Code
function startLine(root, { env = process.env, proc = "/proc" } = {}) {
  const command = path.join(root, "../../bin/circuit-workbench");
  let words = [];
  try {
    fs.accessSync(command, fs.constants.X_OK);
  } catch {
    return "";
  }
  try {
    words = fs
      .readFileSync(path.join(proc, String(env.VSCODE_PID), "cmdline"), "utf8")
      .split("\0")
      .slice(1);
  } catch {} // (then without them)
  // What Virtuoso starts looks for libraries in the folders of Virtuoso first, and some there have
  // the names of ours. So they are looked for as they are here
  const names = ["LD_LIBRARY_PATH", "LD_PRELOAD"];
  const libraries = [
    ...names.flatMap((name) => ["-u", name]),
    ...names.filter((name) => env[name]).map((name) => inShell(`${name}=${env[name]}`)),
  ];
  // (`--reuse-window`: if it does run already, its window comes to the front, and not a second one)
  return [
    "env",
    ...libraries,
    inShell(command),
    "--reuse-window",
    ...flagsIn(words).map(inShell),
    ">/dev/null",
    "2>&1",
    "&",
  ].join(" ");
}

module.exports = { startLine };
