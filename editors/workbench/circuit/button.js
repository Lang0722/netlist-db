// The netlist that the button in Virtuoso has written (virtuoso.il, CwbNetlist). hspiceD calls each
// one input.ckt, and writes over the one before. So what is opened here is a copy with the name of
// the design, tb_ldo.sp, in the folder of its library. The next netlist takes the place of that
// copy, unless something was changed in it that the schematic does not have.
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");

const { stat, rename, rm, mkdir, copyFile, open } = fs.promises;
const plain = (name) => name.replace(/[^\w-]+/g, "_");
const nameOf = ({ top: [, cell, view] }) => plain(view === "schematic" ? cell : `${cell}_${view}`);

// `wish`: what Virtuoso tells of the netlist, { top: [lib, cell, view], netlist: the file, folder:
// the one of its library, time, size }. `bridge`: if it comes from a Virtuoso on another machine
function buttonOf({ kept, base, virtuoso }) {
  const copyIn = (folder, wish, k) => path.join(folder, `${nameOf(wish)}${k ? `-${k}` : ""}.sp`);
  // Is this file the copy of a netlist of the same design?
  const isOf = (file, wish) =>
    path.dirname(file) === wish.folder &&
    new RegExp(`^${nameOf(wish)}(-\\d+)?\\.sp$`).test(path.basename(file));

  // Is the netlist that a Virtuoso on another machine has written on a disk that both have?
  async function isHere({ netlist, time, size }) {
    const is = await stat(netlist).catch(() => undefined);
    return Boolean(is && is.size === size && Math.floor(is.mtimeMs / 1000) === time);
  }
  // The folder for the copy, and how the netlist gets there: `bring(to)` writes it into a file.
  // What is not on this machine comes through the bridge
  async function sourceOf(wish, bridge) {
    const {
      netlist,
      folder,
      top: [lib],
    } = wish;
    if (!bridge || (await isHere(wish))) return { folder, bring: (to) => copyFile(netlist, to) };
    const own = path.join(os.homedir(), "simulation", "circuit-workbench", plain(lib));
    await mkdir(own, { recursive: true });
    return { folder: own, bring: (to) => fetch(wish, bridge, to) };
  }
  // (in parts: between two of them Virtuoso can do something else). `false`: the person does not
  // want to wait for it
  function fetch({ netlist, time, size, top: [, cell] }, bridge, to) {
    return vscode.window.withProgress(
      {
        location: vscode.ProgressLocation.Notification,
        title: `The netlist of ${cell} comes from ${bridge.far}`,
        cancellable: true,
      },
      async (progress, token) => {
        const file = await open(to, "w");
        try {
          for (let from = 0, next; from !== null; from = next) {
            if (token.isCancellationRequested) return false;
            const part = await virtuoso.part(bridge, netlist, from);
            if (part.time !== time) {
              throw new Error(
                "it was written anew in the meantime. Press the button in Virtuoso again",
              );
            }
            await file.write(part.text);
            ({ next } = part);
            progress.report({ increment: (100 * ((next ?? size) - from)) / size });
          }
        } finally {
          await file.close();
        }
      },
    );
  }

  // May a netlist take the place of this file? The person can have changed it, with or without
  // saving that
  async function isFree(file) {
    const { mtimeMs } = await stat(file).catch(() => ({}));
    if (mtimeMs === undefined) return true;
    if (
      vscode.window.tabGroups.all.some(({ tabs }) =>
        tabs.some(
          ({ input, isDirty }) =>
            isDirty && input instanceof vscode.TabInputText && input.uri.fsPath === file,
        ),
      )
    ) {
      return false;
    }
    if (mtimeMs === kept.wroteAt(file)) return true; // (nobody has written into it since then)
    // What was changed since it was opened here can have come into the schematic
    const is = await base.of(file);
    return Boolean(is && is.isSame && is.isSure && is.seen < mtimeMs);
  }

  // The netlist gets its name here. The answer is `{ file, changed }`: the copy, and the one that
  // it would have taken the place of; or undefined: the person does not want it any more
  async function take(wish, bridge) {
    const { folder, bring } = await sourceOf(wish, bridge);
    let k = 0;
    while (!(await isFree(copyIn(folder, wish, k)))) k++;
    const file = copyIn(folder, wish, k);
    const next = `${file}.${crypto.randomBytes(6).toString("hex")}`;
    try {
      if ((await bring(next)) === false) return undefined;
      await rename(next, file); // (all of it at once: the one before can be open)
    } finally {
      await rm(next, { force: true });
    }
    await kept.keepWritten(file, (await stat(file)).mtimeMs);
    const changed = k ? copyIn(folder, wish, k - 1) : undefined;
    // (then the next look at it finds out what it is. It can be large, and nobody waits for this)
    base.written(file, wish.time, changed).catch(() => {});
    return { file, changed };
  }

  return { isOf, isHere, take };
}

module.exports = { buttonOf };
