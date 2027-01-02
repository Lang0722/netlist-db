// The history of the netlists. Git keeps it: each state of a netlist that was seen here is a
// commit, with who made it, when and why (history.js finds that out). This file only calls Git, so
// Git itself can read all of it:
//
//     git --git-dir FOLDER/NAME.git log -p
//
// The netlists of a folder have one repository. It is in the folder of this program and not beside
// them: Virtuoso deletes the folders where it writes, and a repository that the person has there,
// or another system for versions, sees nothing of this.
//
//     refs/heads/main       the versions. A file has the name that it has in the folder; of one
//                           from elsewhere the whole path is below `other-folders`. The address of
//                           the author says who it was: `agent@workbench`, `hand@workbench`, …
//     refs/tags/…           those that the person has given a name
//     refs/notes/commits    what each one changes in the circuit, in words: `git log` shows that,
//                           too
//     refs/notes/together   of several that belong together: what all of them change, with the last
//                           one
//     refs/notes/changes    the same as `commits`, as the engine has told it
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { spawn } = require("child_process");
const { stampsOf } = require("./files");

const { mkdir, mkdtemp, open, realpath, rename, rm, stat, writeFile } = fs.promises;
const MAIN = "refs/heads/main";
const ELSEWHERE = "other-folders";
const NOTHING = "0".repeat(40);
const END = "\x1f"; // (of a part in what Git answers)
// bytes: a file that is no part of the netlist any more is looked at if it is not larger
const SMALL = 2 ** 21;
const LOOSE = 200 * 1024;
// kB and number of what is packed one by one; of more Git makes one pack, where a version takes
// what is different in it
const MANY = 2000;
// What the person has set for Git is for other repositories. A large netlist is not to take the
// memory or the processors of the computer
const SET = [
  "core.fsync=committed",
  "core.quotePath=false",
  "gc.auto=0",
  "pack.threads=1",
  "pack.windowMemory=300m",
  "safe.directory=*",
].flatMap((one) => ["-c", one]);
// the last lines of a commit, and what they are in a version
const FIELDS = { Asked: "asked", Turn: "turn", Made: "made" };
// what follows is not of this version alone
const TOGETHER = /^Together with the .*version.* before it:$/m;
const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const linesOf = (data) => data.toString().split("\n").filter(Boolean);
const oneLine = (text) =>
  String(text)
    .replace(/[\s\0-\x1f\x7f]+/g, " ")
    .trim();
const plain = (text) =>
  String(text)
    .replace(/[\0-\x08\x0b-\x1f\x7f]/g, "")
    .trim();

// The history of the files in a folder. All paths that it takes and gives are those on the disk
class Repository {
  constructor(tool, place, folder) {
    Object.assign(this, {
      tool,
      place,
      folder,
      last: Promise.resolve(),
      seen: new Map(),
      trees: new Map(),
      told: new Map(),
    });
    const { PATH, TMPDIR } = process.env;
    const home = path.dirname(place); // (without a `.gitconfig`)
    this.env = {
      PATH,
      ...(TMPDIR && { TMPDIR }),
      HOME: home,
      XDG_CONFIG_HOME: home,
      LC_ALL: "C",
      GIT_CONFIG_NOSYSTEM: "1",
      ...(path.isAbsolute(tool) && { GIT_EXEC_PATH: path.dirname(tool) }),
    };
  }
  inTurn(act) {
    return (this.last = this.last.then(act, act));
  }

  // ------------------------------------------------------------------------- the program git

  // What it answers. `input`: what it reads; `to`: the file that gets the answer
  run(args, { input = "", to = "pipe", env, isQuiet } = {}) {
    return new Promise((done, failed) => {
      const own = spawn(
        this.tool,
        [...SET, "--literal-pathspecs", `--git-dir=${this.place}`, ...args],
        { env: { ...this.env, ...env }, stdio: ["pipe", to, "pipe"] },
      );
      const said = [];
      const wrong = [];
      own.on("error", (e) =>
        failed(new Error(e.code === "ENOENT" ? "the program git is not there" : e.message)),
      );
      own.stdin.on("error", () => {});
      own.stdin.end(input);
      if (own.stdout) own.stdout.on("data", (data) => said.push(data));
      own.stderr.on("data", (data) => wrong.push(data));
      own.on("close", (code) =>
        code === 0
          ? done(Buffer.concat(said))
          : failed(
              new Error(
                Buffer.concat(wrong)
                  .toString()
                  .replace(/^(fatal|error): /gm, "")
                  .trim() || `git ${args[0]} has failed`,
              ),
            ),
      );
      if (isQuiet && own.pid) {
        try {
          os.setPriority(own.pid, 19);
        } catch {}
      } // (it is over already)
    });
  }
  // The same, when another window is at work there, too: then it waits. What a program has locked
  // that was killed is free again after a minute
  async git(args, more) {
    for (let k = 0; ; k++) {
      try {
        return await this.run(args, more);
      } catch (e) {
        const [, lock] = /'([^'\n]+\.lock)': File exists/.exec(e.message) || [];
        const is = lock && lock.startsWith(this.place) && (await stat(lock).catch(() => undefined));
        if (!lock || k > 200) throw e;
        if (is && Date.now() - is.mtimeMs > 60000) await rm(lock, { force: true });
        else await wait(50);
      }
    }
  }
  async begin() {
    if (fs.existsSync(path.join(this.place, "HEAD"))) return;
    await mkdir(path.dirname(this.place), { recursive: true, mode: 0o700 });
    const own = await mkdtemp(`${this.place}-`);
    const run = (...args) => new Repository(this.tool, own, this.folder).run(args);
    await run("init", "--quiet", "--bare", "--template=");
    await run("symbolic-ref", "HEAD", MAIN);
    await writeFile(
      path.join(own, "description"),
      `The netlists in ${this.folder}, as the Circuit Workbench has seen them\n`,
    );
    // (another window was faster)
    await rename(own, this.place).catch(() => rm(own, { recursive: true, force: true }));
    // (somebody can have deleted the one that was there)
    for (const one of [this.seen, this.trees, this.told]) one.clear();
  }

  // --------------------------------------------------------------------------- files and texts

  nameOf(file) {
    const own = path.relative(this.folder, file);
    return own.startsWith("..") ? ELSEWHERE + file : own;
  }
  fileOf(name) {
    return name.startsWith(`${ELSEWHERE}/`)
      ? name.slice(ELSEWHERE.length)
      : path.join(this.folder, name);
  }
  // The ids of the texts that the files have now. With `-w` the repository keeps them
  async idsOf(files, ...more) {
    return linesOf(
      await this.git(["hash-object", ...more, "--no-filters", "--stdin-paths"], {
        input: `${files.join("\n")}\n`,
      }),
    );
  }
  // The texts that the files have now are kept: file => its id. One that is not there has none
  async keep(files) {
    const stamps = await stampsOf(files);
    const there = files.filter((file) => stamps.get(file));
    const is = (file) => this.seen.get(file) || {};
    const open = there.filter((file) => is(file).stamp !== stamps.get(file));
    if (open.length) {
      const ids = await this.idsOf(open, "-w");
      const after = await stampsOf(open);
      for (const file of open) {
        if (after.get(file) !== stamps.get(file)) {
          throw Object.assign(new Error(`${path.basename(file)} is being written`), {
            isBusy: true,
          });
        }
      }
      // (one that was written just now can be written again in the same moment, and look the same
      // then)
      open.forEach((file, k) =>
        this.seen.set(file, {
          stamp: Date.now() - parseFloat(stamps.get(file)) > 2000 && stamps.get(file),
          id: ids[k],
        }),
      );
    }
    return new Map(there.map((file) => [file, is(file).id]));
  }
  // All files of a version: name => the id of its text
  async treeOf(id) {
    if (!id) return new Map();
    if (!this.trees.has(id)) {
      const all = (await this.git(["ls-tree", "-r", "-z", id]))
        .toString()
        .split("\0")
        .filter(Boolean)
        .map((line) => {
          const [what, name] = line.split("\t");
          return [name, what.split(" ")[2]];
        });
      if (this.trees.size > 20) this.trees.clear();
      this.trees.set(id, new Map(all));
    }
    return this.trees.get(id);
  }
  text(id, file) {
    return this.git(["cat-file", "blob", `${id}:${this.nameOf(file)}`]);
  }
  // How many bytes that has; undefined: the version does not have the file
  size(id, file) {
    return this.git(["cat-file", "-s", `${id}:${this.nameOf(file)}`]).then(Number, () => undefined);
  }
  // The files that these versions have changed, and what is different in one of them between two
  // versions, as Git writes it
  async changedIn(ids) {
    return [
      ...new Set(
        (
          await this.git(
            ["diff-tree", "--stdin", "--no-commit-id", "--root", "-r", "-z", "--name-only"],
            { input: `${ids.join("\n")}\n` },
          )
        )
          .toString()
          .split("\0")
          .filter(Boolean),
      ),
    ].map((name) => this.fileOf(name));
  }
  difference(was, id, file) {
    return this.git(["diff-tree", "-p", was, id, "--", this.nameOf(file)]);
  }
  // The same for all of these files that are different, as agents tell of a change: `{ file: {
  // type, content | unified_diff } }`. Of more than `most` letters it has only the type
  async changesSince(was, id, files, most) {
    const [then, now] = [await this.treeOf(was), await this.treeOf(id)];
    const told = {};
    for (const file of files) {
      const name = this.nameOf(file);
      const [had, has] = [then.get(name), now.get(name)];
      const of = has ? id : was;
      if (had === has) continue;
      const isSame = had && has;
      const isLong = !isSame && (await this.size(of, file)) > most;
      const text = isLong
        ? ""
        : String(isSame ? await this.difference(was, id, file) : await this.text(of, file)); // (its first lines name the file)
      told[file] = {
        type: isSame ? "update" : has ? "add" : "delete",
        ...(!isLong &&
          text.length <= most &&
          (isSame ? { unified_diff: text.slice(text.indexOf("\n@@") + 1) } : { content: text })),
      };
    }
    return told;
  }
  // Are these files the same in two versions?
  async isSame(one, other, files) {
    const [a, b] = [await this.treeOf(one), await this.treeOf(other)];
    return files.every((file) => a.get(this.nameOf(file)) === b.get(this.nameOf(file)));
  }
  // Which files are different in a version and on the disk. `files`: those of the netlist. It can
  // have had others then: of these, those that are not as in the newest version, or are gone, and
  // small ones that somebody has changed since, when nobody here looked after them any more
  async differences(id, files) {
    const [then, newest, now] = [
      await this.treeOf(id),
      await this.treeOf(await this.head()),
      await this.keep(files),
    ];
    const all = [...then].map(([name, text]) => ({
      file: this.fileOf(name),
      text,
      isNewest: newest.get(name) === text,
    }));
    const others = all
      .filter(({ file, isNewest }) => isNewest && !files.includes(file))
      .map(({ file }) => file);
    const stamps = await stampsOf(others);
    const small = others.filter((file) => Number((stamps.get(file) || "").split(" ")[1]) <= SMALL);
    const ids = small.length ? await this.idsOf(small).catch(() => []) : [];
    const also = new Map(ids.map((own, k) => [small[k], own]));
    return all
      .filter(({ file, text, isNewest }) =>
        files.includes(file)
          ? now.get(file) !== text
          : !isNewest || !stamps.get(file) || (also.has(file) && also.get(file) !== text),
      )
      .map(({ file }) => file);
  }
  // The texts of a version are in files for as long as `act([[file, own], …])` is at work, for the
  // engine. Those that are the same on the disk are left out, unless all of them are
  async withTexts(id, files, act) {
    const folder = await mkdtemp(path.join(os.tmpdir(), "circuit-"));
    const all = [];
    try {
      for (const file of await this.differences(id, files)) {
        const own = path.join(folder, String(all.length));
        const to = await open(own, "wx", 0o600);
        await this.git(["cat-file", "blob", `${id}:${this.nameOf(file)}`], { to: to.fd }).finally(
          () => to.close(),
        );
        all.push([file, own]);
      }
      return await act(all.length ? all : [[files[0], files[0]]]);
    } finally {
      await rm(folder, { recursive: true, force: true });
    }
  }

  // ------------------------------------------------------------------------------ versions

  head() {
    return this.git(["rev-parse", "--verify", "--quiet", MAIN]).then(
      (id) => id.toString().trim(),
      () => undefined,
    );
  }
  // The netlist is as its files are now. If one of them is different from the newest version that
  // is a new one, and `who({ changed: these files, added: those of them that no version had,
  // isFirst, before: the newest version })` tells of it: `{ by, name, time, title, text, asked,
  // turn, made }`. `files`: the netlist, and what it includes
  add(files, who) {
    return this.inTurn(async () => {
      await this.begin();
      const ids = await this.keep(files);
      for (;;) {
        // (without the netlist itself it is no state of it: a program that writes it anew can
        // delete it first)
        const head = await this.head();
        const tree = await this.treeOf(head);
        const changed = ids.has(files[0])
          ? files.filter((file) => tree.get(this.nameOf(file)) !== ids.get(file))
          : [];
        if (changed.length) {
          const added = changed.filter((file) => !tree.has(this.nameOf(file)));
          const isFirst = added.includes(files[0]);
          const [last] = isFirst ? [] : await this.list([files[0]], { most: 1 });
          if (
            !(await this.commit(
              head,
              new Map(changed.map((file) => [this.nameOf(file), ids.get(file)])),
              await who({ changed, added, isFirst, before: last }),
            ))
          ) {
            continue;
          }
        }
        const [version, before] = await this.list(files, { most: 2 });
        if (changed.length) this.pack();
        return { version, before, isNew: changed.length > 0 };
      }
    });
  }
  // The answer is undefined when another window has added one meanwhile
  async commit(head, changed, { by, name = by, time = Date.now(), title, text = "", ...more }) {
    const index = path.join(this.place, `index-${crypto.randomBytes(6).toString("hex")}`);
    const env = { GIT_INDEX_FILE: index };
    const fields = Object.entries(FIELDS)
      .filter(([, key]) => more[key])
      .map(([field, key]) => `${field}: ${oneLine(more[key])}`);
    try {
      if (head) await this.git(["read-tree", head], { env });
      await this.git(["update-index", "--replace", "-z", "--index-info"], {
        env,
        input: [...changed]
          .map(([file, id]) => `${id ? "100644" : "0"} ${id || NOTHING}\t${file}\0`)
          .join(""),
      });
      const tree = (await this.git(["write-tree"], { env })).toString().trim();
      const own = (
        await this.git(["commit-tree", tree, ...(head ? ["-p", head] : [])], {
          env: whoOf(by, name, time),
          input: [oneLine(title), plain(text), fields.join("\n")].filter(Boolean).join("\n\n"),
        })
      )
        .toString()
        .trim();
      await this.git(["update-ref", MAIN, own, head || NOTHING]);
      return own;
    } catch (e) {
      if (/but expected|already exists/.test(e.message)) return undefined;
      throw e;
    } finally {
      await rm(index, { force: true });
    }
  }
  // The versions that are different in these files, the newest first: `{ id, time, by, title, text,
  // asked, turn, made, words: [what is different in the circuit], together: [the same of it and all
  // before it that belong to it], name }`. `words` is undefined when nobody has compared it
  async list(files, { most = 1e9, skip = 0 } = {}) {
    if (!(await this.head())) return [];
    const input = [MAIN, "--", ...files.map((file) => this.nameOf(file))].join("\n") + "\n";
    const [said, names] = await Promise.all([
      this.git(
        [
          "log",
          "-z",
          `--max-count=${most}`,
          `--skip=${skip}`,
          "--notes=commits",
          "--notes=together",
          "--format=%H%x1f%at%x1f%ae%x1f%B%x1f%N",
          "--stdin",
        ],
        { input },
      ),
      this.names(),
    ]);
    return said
      .toString()
      .split("\0")
      .filter(Boolean)
      .map((one) => {
        const [id, time, address, message, note] = one.split(END);
        const parts = message.trim().split("\n\n");
        const last = parts
          .at(-1)
          .split("\n")
          .map((line) => /^(\w+): (.*)$/.exec(line));
        const more = {};
        if (parts.length > 1 && last.every((found) => found && FIELDS[found[1]])) {
          for (const [, field, value] of (parts.pop(), last)) more[FIELDS[field]] = value;
        }
        const [words, together] = note
          .split(TOGETHER)
          .map((text) => (text.trim() ? text.trim().split("\n") : undefined));
        return {
          id,
          time: time * 1000,
          by: address.split("@")[0],
          title: parts[0],
          text: parts.slice(1).join("\n\n"),
          ...more,
          words,
          ...(together && { together }),
          name: names.get(id),
        };
      });
  }
  // What is different in it from the one before: in words, and as the engine has told it
  note(id, words, changes) {
    return this.inTurn(async () => {
      for (const [ref, input] of [
        ["changes", JSON.stringify(changes)],
        ["commits", words.join("\n")],
      ]) {
        await this.git(["notes", `--ref=${ref}`, "add", "-f", "-F", "-", id], {
          input,
          env: whoOf("workbench"),
        });
      }
    });
  }
  // What this version and the ones before it change, `count` in all, in words
  together(id, count, words) {
    return this.inTurn(() =>
      this.git(["notes", "--ref=together", "add", "-f", "-F", "-", id], {
        input: `Together with the ${count > 2 ? `${count - 1} versions` : "version"} before it:\n${words.join("\n")}`,
        env: whoOf("workbench"),
      }),
    );
  }
  // What the engine has told of all versions: their id => its answer
  async allChanges() {
    const rows = await this.changeNotes();
    const open = rows.filter(([note, id]) => (this.told.get(id) || {}).note !== note);
    await this.readNotes(open, (id, note, changes) => this.told.set(id, { note, changes }));
    return new Map(rows.map(([, id]) => [id, this.told.get(id).changes]));
  }
  // The same of some of them, one after the other: `take(id, changes)`. Nothing of it is kept here
  async eachChange(ids, take) {
    await this.readNotes(
      (await this.changeNotes()).filter(([, id]) => ids.has(id)),
      (id, _, changes) => take(id, changes),
    );
  }
  async changeNotes() {
    return linesOf(await this.git(["notes", "--ref=changes", "list"])).map((line) =>
      line.split(" "),
    );
  }
  async readNotes(rows, take) {
    const said = rows.length
      ? await this.git(["cat-file", "--batch"], {
          input: `${rows.map(([note]) => note).join("\n")}\n`,
        })
      : "";
    for (let k = 0, at = 0; k < rows.length; k++) {
      const start = said.indexOf("\n", at) + 1;
      const size = Number(said.toString("latin1", at, start).split(" ")[2]);
      take(rows[k][1], rows[k][0], JSON.parse(said.toString("utf8", start, start + size)));
      at = start + size + 1;
    }
  }

  // ------------------------------------------------------------------------------- names

  async names() {
    const all = await this.git([
      "for-each-ref",
      "--format=%(*objectname)%1f%(objectname)%1f%(refname:short)%1f%(contents)%00",
      "refs/tags",
    ]);
    return new Map(
      all
        .toString()
        .split("\0")
        .map((one) => one.trim().split(END))
        .filter((one) => one.length > 3)
        .map(([of, own, tag, words]) => [of || own, of ? words.trim() : tag]),
    ); // (a tag without words is not from here)
  }
  // What the person calls a version; "": nothing any more. The answer is false when another one has
  // that name
  name(id, words) {
    return this.inTurn(async () => {
      const had = linesOf(await this.git(["tag", "--points-at", id]));
      const tag =
        oneLine(words)
          .replace(/[\0-\x20~^:?*[\\\x7f]+|\.\.+|@\{|\/+/g, "-")
          .replace(/^[-.]+|(\.lock|[-.])+$/g, "") || "version";
      if (!oneLine(words)) return had.length > 0 && void (await this.git(["tag", "-d", ...had]));
      if (!had.includes(tag) && linesOf(await this.git(["tag", "--list", tag])).length) {
        return false;
      }
      await this.git(["tag", "-f", "-a", "-F", "-", tag, id], {
        input: oneLine(words),
        env: whoOf("hand"),
      });
      for (const one of had) if (one !== tag) await this.git(["tag", "-d", one]);
      return true;
    });
  }

  // -------------------------------------------------------------------------------- its room

  // Each text is packed by itself at first: a version of a large netlist takes as much as all of
  // it. Git makes one pack of them in the background
  async pack() {
    if (this.packing) return this.packing;
    const { count = 0, size = 0 } = Object.fromEntries(
      linesOf(await this.git(["count-objects", "-v"]).catch(() => "")).map((line) =>
        line.split(": "),
      ),
    );
    if (Number(count) > MANY || Number(size) > LOOSE) {
      return (this.packing = this.git(["gc", "--quiet"], { isQuiet: true })
        .catch(() => {})
        .finally(() => (this.packing = undefined)));
    }
  }
}
function whoOf(by, name = by, time = Date.now()) {
  const away = -new Date(time).getTimezoneOffset();
  const zone = `${away < 0 ? "-" : "+"}${String(Math.floor(Math.abs(away) / 60)).padStart(2, "0")}${String(Math.abs(away) % 60).padStart(2, "0")}`;
  const at = (ms) => `${Math.floor(ms / 1000)} ${zone}`;
  return {
    GIT_AUTHOR_NAME: name,
    GIT_AUTHOR_EMAIL: `${by}@workbench`,
    GIT_AUTHOR_DATE: at(time),
    GIT_COMMITTER_NAME: "Circuit Workbench",
    GIT_COMMITTER_EMAIL: "workbench",
    GIT_COMMITTER_DATE: at(Date.now()),
  };
}

class Versions {
  // `tool`: the program git. `folder`: where the repositories are
  constructor(tool, folder) {
    Object.assign(this, { tool, folder, all: new Map() });
  }
  // The history of a netlist, and of those beside it
  async of(file) {
    const beside = path.dirname(file);
    if (!this.all.has(beside)) {
      const real = await realpath(beside).catch(() => beside);
      const name = `${path.basename(real).slice(0, 60) || "root"}-${crypto.createHash("sha1").update(real).digest("hex").slice(0, 8)}.git`;
      if (!this.all.has(beside)) {
        this.all.set(beside, new Repository(this.tool, path.join(this.folder, name), beside));
      }
    }
    return this.all.get(beside);
  }
}

module.exports = { Versions, Repository };
