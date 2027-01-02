// What was changed in a netlist goes into the schematics in Virtuoso that it was written from.
// base.js knows what Virtuoso wrote, the engine what is different since then, update.js what has to
// be done for that in a schematic, and virtuoso.il does it. This file brings them together and
// keeps where it stands. The page shows that (media/ahead.js), and the designer asks for each step:
// to look, to change, to save, to discard it.
const fs = require("fs");
const { errorIn } = require("./virtuoso");
const { Plan, asked, connected } = require("./update");
const { low, chainsOf, netsOf } = require("./names");

// elements of a cell, or nets of it with another name (the engine tells no more of these)
const LARGE = 20000;
// A fault: the Virtuoso is not there any more. (Of one on another machine that is known only when
// its machine has said so)
const isGone = ({ kind, why }) =>
  /^(off|token)$/.test(kind) || (kind === "far" && /^(none|key|other)$/.test(why));
const idOf = ({ lib, cell, view }) => [lib, cell, view].join("/");
const some = (n, what) => `${n} ${what}${n === 1 ? "" : "s"}`;
// Another name of the lines, or other values of the layout (ad, pd …): the kit works these out from
// the sizes
const isLayout = (row) => row.is === "changed" && !row.of && !row.values && !row.pins;
// Lines that are different: a net became one of all levels, or is none any more. In Virtuoso a net
// is one when its name ends with `!`
const isGlobal = ([was, now]) => /^\.global /i.test(was || now);
const isByName = ([was, now]) => !was && now.endsWith("!");
const has = ({ items }, ...states) => items.some(({ state }) => states.includes(state));

// Why a schematic cannot be changed from here now: [what it is, what to do]
function whyNot({ edited, ours, lock, writable, current }) {
  const [, who = "Somebody"] = /^LoginName[\s:]+(\S+)/m.exec(lock || "") || [];
  const [, where] = /^HostName[\s:]+(\S+)/m.exec(lock || "") || [];
  if (edited && !ours) {
    return [
      "It has changes in Virtuoso that are not saved",
      "They were not made from here. Save them in Virtuoso or discard them, then look again.",
    ];
  }
  if (lock) {
    return [
      `${who} has it open to edit it${where ? ` on ${where}` : ""}`,
      "Only one can change it at a time. Look again when it is closed there.",
    ];
  }
  if (!writable) {
    return [
      "You may not write it",
      "If its library is under version control, check it out first, then look again.",
    ];
  }
  if (!current) {
    return [
      "It was changed without a check",
      "Choose Check and Save in Virtuoso, then look again.",
    ];
  }
  return undefined;
}
// Why Virtuoso does not have it
const whyAbsent = ({ lib, cell, view }, { what, views }) =>
  what === "library"
    ? [`This Virtuoso does not know the library ${lib}`, "Was it started in another folder?"]
    : what === "cell"
      ? [`The library ${lib} has no cell ${cell}`, ""]
      : what === "view"
        ? [`The cell ${cell} has no view ${view}`, views ? `It has: ${views.join(", ")}.` : ""]
        : [
            `The netlist was written from the view ${view}`,
            "That is not a schematic, so its devices are other ones.",
          ];
const marked = (n, one, more) =>
  `${n === 1 ? "It is" : "They are"} marked in the schematic. ${n === 1 ? one : more}`;
// What the answer to a change means for the designer: ["good" | "note" | "warning" | "error",
// title, text]. `left`: devices that are not as the netlist has them, although that was asked for
function saidOf({ state, errors, warnings, trouble: kept }, no, left) {
  const trouble = kept ? errorIn(kept).slice(0, 300) : "";
  if (state === "lost") {
    return [
      "warning",
      "The line to Virtuoso broke while it was changed",
      "The list shows it as it is now.",
    ];
  }
  if (state === "moved") {
    return [
      "warning",
      "Nothing is changed yet: it was changed in Virtuoso meanwhile",
      "The list shows it as it is now. Look at it, then choose the button again.",
    ];
  }
  if (state === "locked") {
    return no
      ? undefined
      : ["error", "Virtuoso does not let it be changed", "Its main window says why."];
  }
  if (state === "failed") {
    return [
      "error",
      "Virtuoso could not make the change, so the schematic is as it was",
      trouble || "Its main window says why.",
    ];
  }
  if (errors) {
    return [
      "error",
      `The check of Virtuoso finds ${some(errors, "error")} in it`,
      marked(
        errors,
        "With it, the schematic cannot be saved.",
        "With them, the schematic cannot be saved.",
      ),
    ];
  }
  if (trouble) return ["warning", "Virtuoso reports an error", trouble];
  if (left.length) {
    return [
      "warning",
      `Virtuoso has not taken all of it as it is in the netlist: ${left.slice(0, 5).join(", ")}`,
      "The list shows what the schematic has now.",
    ];
  }
  return warnings
    ? [
        "note",
        `The check of Virtuoso finds ${some(warnings, "warning")} in it`,
        marked(warnings, "It may have been there before.", "Some may have been there before."),
      ]
    : undefined;
}

// `sheets`: the schematics with something to do. A sheet belongs to one reading of the netlist: {
// id, name, cell: the engine's rows, level, file, stamp, made: when Virtuoso wrote it, why it
// cannot be looked at, from: { lib, cell, view }, done: the rows that the saved schematic has, put:
// Map(row: its statement in the netlist) of those that were seen in it }, and after a look { look,
// symbols, plan, no: why it cannot be changed, check, said }.
//
// `unsaved`: Map(id: { id, name, from, deck, sheets }), the schematics that are changed and not
// saved. What was put into them counts as theirs, so a value that is changed once more goes there,
// too
//
// `missing`: what was changed here before Virtuoso wrote the netlist anew, and is not in that one:
// { file, made, and what carry.js says of it }
//
// `fault`: what went wrong on the way to Virtuoso, in words, and `away`: that Fault (bridge.js)
class Sync {
  // `virtuoso`, `base`, `origins`: the parts of it. `faultOf(e)`: what a fault of the way to
  // Virtuoso is, in words. `tell(ahead)`: the page has something new to show (`view`)
  constructor(parts) {
    Object.assign(this, parts, {
      netlist: undefined,
      about: undefined,
      sheets: [],
      unsaved: new Map(),
      missing: undefined,
      atWork: undefined,
      now: "",
      isSlow: false,
      fault: undefined,
      away: undefined,
    });
  }
  say() {
    this.tell(this.view());
  }

  // ------------------------------------------------------------- what is different

  // The netlist was read, or read again: { deck, files, stamp, ask, since, carry, put, isOpen }.
  // `stamp`: of the netlist before it was read; `ask` asks the engine, `since(texts)` tells what is
  // different since files of it had these texts, and `isOpen()` is false when another one is open.
  // `carry(file, { was, own })`: what carry.js says of an earlier netlist, and `put(file, text,
  // words, then)` writes it
  async read(netlist) {
    const isOther = !this.netlist || this.netlist.deck !== netlist.deck;
    const isOld = () => this.netlist !== netlist || !netlist.isOpen();
    this.netlist = netlist;
    if (isOther) {
      Object.assign(this, {
        about: undefined,
        sheets: [],
        fault: undefined,
        away: undefined,
        missing: undefined,
      });
      this.say();
    }
    const reading = (this.reading = {});
    const stamp = await netlist.stamp;
    const known = (
      await Promise.all(
        netlist.files.map(async (file) => ({
          file,
          ...(await this.base.of(file).catch(() => undefined)),
          ...(file === netlist.deck && { stamp }),
        })),
      )
    ).filter((one) => one.made !== undefined || one.isUnknown);
    const texts = {};
    const sheets = [];
    const names = {};
    const abouts = new Map(known.map((one) => [one.file, one]));
    const open = [...this.unsaved.values()].filter(({ deck }) => deck === netlist.deck);
    for (const { file, isSame, isUnknown, made } of known) {
      const put = open
        .flatMap((one) => one.sheets)
        .filter((sheet) => sheet.file === file && sheet.made === made && sheet.put.size)
        .map((sheet) => [...sheet.put.values()]); // (one from before this netlist says nothing of it)
      if (!isUnknown && (!isSame || put.length)) texts[file] = await this.base.text(file, put);
      for (const one of (await this.origins.of(file).catch(() => ({ cells: [] }))).cells) {
        names[one.name] = one;
      }
    }
    if (isOld()) return;
    const told = Object.keys(texts).length
      ? await netlist.since(texts)
      : { cells: [], new: [], gone: [], params: [], lines: [] };
    // (one that is not saved is shown, too, when nothing is left to do in it)
    const cells = (told.cells || []).filter(
      ({ rows, ports, defaults = [] }) => ports || defaults.length || !rows.every(isLayout),
    );
    const others = open
      .map((one) => one.sheets[one.sheets.length - 1].cell)
      .filter(({ definition }) => !cells.some((one) => one.definition === definition));
    for (const cell of [
      ...cells,
      ...others.map(({ cell: name, definition, path, copies }) => ({
        cell: name,
        definition,
        path,
        copies,
        rows: [],
        count: 0,
      })),
    ]) {
      const level = await netlist.ask("children", cell.path);
      const file = level.file || netlist.deck;
      const from = level.error
        ? undefined
        : await this.origins.at(file, level.line).catch(() => undefined);
      const name = cell.cell || (from && from.cell) || "The top level";
      const why = level.error
        ? ["It cannot be read", level.error]
        : !from || !from.lib
          ? [
              "The netlist does not say which schematic this is",
              "So its changes are to be made by hand.",
            ]
          : cell.count > cell.rows.length ||
              level.count > LARGE ||
              (cell.nets || []).length >= LARGE
            ? ["It is too different", "These are too many changes to bring over one by one."]
            : undefined;
      const { stamp: of, made } = abouts.get(file) || {};
      sheets.push({
        id: from ? idOf(from) : name,
        name,
        cell,
        level,
        file,
        stamp: of,
        made,
        why,
        from: from && { lib: from.lib, cell: from.cell, view: from.view || "schematic" },
        done: new Set(),
        put: new Map(),
      });
    }
    if (isOld() || this.reading !== reading) return;
    Object.assign(this, {
      sheets,
      names,
      fault: told.error && ["The changes of this netlist are not known", told.error],
    });
    this.about = known.length
      ? { files: known, new: told.new || [], params: told.params || [], lines: told.lines || [] }
      : undefined;
    this.say();
    await this.findMissing(() => isOld() || this.reading !== reading);
  }
  // The right netlist to compare with: another file, which Virtuoso wrote, or the netlist as it is
  // now
  async take(file) {
    const { files } = this.about;
    const text = file && (await fs.promises.readFile(file, "latin1"));
    if (text) {
      await this.base.take(
        (files.find(({ made }) => made && text.slice(0, 65536).includes(made)) || files[0]).file,
        text,
        true,
      );
    } else {
      for (const one of files) {
        if (one.isUnknown || !one.isSame) await this.base.take(one.file, undefined, true);
      }
    }
    for (const one of files) this.origins.forget(one.file);
    await this.read(this.netlist);
  }

  // What was changed here in an earlier netlist, before Virtuoso wrote the next one over it. What
  // that one has by now is not missing
  async findMissing(isOld = () => false) {
    const { netlist, about } = this;
    const all = (
      await Promise.all(
        (about ? about.files : []).map(async ({ file }) =>
          (await this.base.left(file)).map((one) => ({ file, ...one })),
        ),
      )
    ).flat();
    let missing;
    for (const { file, made, was, own } of all) {
      // (nobody can read the one from then)
      const told = await netlist.carry(file, { was, own }).catch(() => undefined);
      if (isOld()) return;
      if (told && told.count + told.left.length) {
        missing = { file, made, ...told };
        break;
      }
      if (told) await this.base.settle(file, made);
    }
    if (isOld() || !(missing || this.missing)) return;
    this.missing = missing;
    this.say();
  }
  // It goes into the netlist. The answer is what has gone there, as `missing` has it
  async bring() {
    if (
      this.missing &&
      (await fs.promises.readFile(this.missing.file, "latin1")) !== this.missing.next
    ) {
      await this.findMissing();
    } // (somebody has changed it since then)
    const { netlist, missing } = this;
    if (
      !missing ||
      !missing.count ||
      !(await netlist.put(missing.file, missing.text, missing.words, () =>
        this.base.settle(missing.file, missing.made),
      ))
    ) {
      return undefined;
    }
    if (this.missing === missing) this.missing = undefined;
    this.say();
    return missing;
  }
  // Nobody wants it in this netlist
  async drop() {
    const { file, made } = this.missing || {};
    if (!file) return;
    await this.base.settle(file, made);
    await this.findMissing(); // (there can be an older one)
  }

  // What the page shows; undefined: Virtuoso has not written the netlist. `count`: how many changes
  // are not in the schematics
  view() {
    const { about, atWork, now, isSlow, fault } = this;
    const missing =
      this.missing &&
      (({ count, words, left, found }) => ({
        count,
        words,
        left,
        ...(found.length && { found }),
      }))(this.missing);
    const unsaved = [...this.unsaved.values()].map(({ id, name }) => ({ id, name }));
    if (!about) {
      return unsaved.length || fault
        ? {
            count: 0,
            sheets: [],
            unsaved,
            atWork,
            now,
            isSlow,
            fault,
            new: [],
            params: [],
            lines: [],
            globals: [],
          }
        : undefined;
    }
    const sheets = this.sheets.map((sheet) => this.viewOf(sheet));
    const dated = about.files.filter(({ isUnknown }) => !isUnknown);
    const globals = about.lines.filter((line) => isGlobal(line) && !isByName(line));
    return {
      sheets,
      unsaved,
      missing,
      atWork,
      now,
      isSlow,
      fault,
      new: about.new,
      params: about.params,
      lines: about.lines.filter((line) => !isGlobal(line)),
      globals,
      count: sheets.reduce(
        (sum, { rows, ports, defaults }) =>
          sum +
          rows.filter(({ state, isDone }) => !isDone && state !== "is").length +
          (ports ? 1 : 0) +
          (defaults || []).length,
        about.new.length + globals.length,
      ),
      isUnknown: !dated.length,
      isSure: dated.every(({ isSure }) => isSure),
      made: dated.map(({ made }) => made)[0],
      seen: Math.max(...dated.map(({ seen }) => seen)),
    };
  }
  viewOf(sheet) {
    const { id, name, cell, from, why, isAbsent, plan, no, said, check } = sheet;
    const before = (this.unsaved.get(id) || { sheets: [] }).sheets.filter((one) => one !== sheet);
    const rowsOf = ({ cell: { rows }, plan: own, done }) => {
      const found = new Map((own ? own.rows : []).map((one) => [one.row, one]));
      return rows
        .filter((row) => !isLayout(row))
        .map((row) => {
          const { items = [], part } = found.get(row) || {};
          const state = has({ items }, "do")
            ? "do"
            : has({ items }, "other")
              ? "other"
              : has({ items }, "hand") || (why && !isAbsent)
                ? "hand"
                : items.length
                  ? "is"
                  : undefined;
          return [row, { ...row, items, part, state, isDone: done.has(row) }];
        });
    };
    const rows = [
      ...rowsOf(sheet),
      ...before.flatMap((one) =>
        rowsOf(one).filter(([row, { state }]) => one.put.has(row) && state === "is"),
      ),
    ].map(([, one]) => one);
    return {
      id,
      name,
      lib: from && from.lib,
      path: cell.path,
      copies: cell.copies,
      definition: cell.definition,
      ports: cell.ports,
      defaults: cell.defaults,
      rows,
      isLooked: plan !== undefined || why !== undefined,
      isUnsaved: this.unsaved.has(id),
      why,
      isAbsent,
      no,
      said,
      check,
    };
  }

  // ------------------------------------------------------------- the steps

  // One after the other. Virtuoso can be busy, or a dialog is open in it: then this takes a while
  async work(doing, act) {
    if (this.atWork) return;
    Object.assign(this, { atWork: doing, now: "", fault: undefined, away: undefined });
    this.say();
    const slow = setTimeout(() => {
      this.isSlow = true;
      this.say();
    }, 5000);
    try {
      await act();
    } catch (e) {
      if (!e.kind) {
        this.fault = ["A fault of this program", e.message];
        throw e;
      } // (or the page would ask again and again)
      if (isGone(e)) await this.lose();
      Object.assign(this, { fault: this.faultOf(e), away: e });
    } finally {
      clearTimeout(slow);
      Object.assign(this, { atWork: undefined, now: "", isSlow: false });
      this.say();
    }
  }
  at({ name }) {
    this.now = name;
    this.say();
  }
  // Nobody is there any more. What was not saved is gone, too, or the next look finds it
  async lose() {
    this.unsaved.clear();
    await this.read(this.netlist);
  }

  look() {
    return this.work("look", async () => {
      for (const one of await this.closed()) await this.over(one);
      for (const sheet of this.sheets.filter(({ why, isAbsent }) => !why || isAbsent)) {
        if (!this.sheets.includes(sheet)) break; // (the netlist was read again)
        sheet.said = undefined;
        await this.lookAt(sheet);
      }
    });
  }
  // `isHome`: there is a change from here in it, or there was one a moment ago. Another Virtuoso
  // would show it without that
  async lookAt(sheet, isHome = this.unsaved.has(sheet.id)) {
    const { from, cell, level, id } = sheet;
    Object.assign(sheet, {
      plan: undefined,
      why: undefined,
      no: undefined,
      check: undefined,
      isAbsent: false,
    });
    this.at(sheet);
    sheet.sim = sheet.sim || (await simOf(sheet.file));
    const look = await this.virtuoso.read(from, asked(cell, level), sheet.sim, isHome);
    if (look.state !== "read") {
      this.unsaved.delete(id);
      return void Object.assign(sheet, {
        isAbsent: true,
        why:
          look.state === "absent"
            ? whyAbsent(from, look)
            : ["Virtuoso did not open it", "Its main window says why."],
      });
    }
    Object.assign(sheet, { look, symbols: {}, no: whyNot(look) });
    sheet.plan = await this.plan(sheet);
    if (look.edited && look.ours) this.hold(sheet);
    else this.unsaved.delete(id);
    // what is different although the netlist has not changed there: somebody has changed the
    // schematic
    const rows = new Set(
      sheet.plan.rows
        .filter(({ items }) => items.some(({ state }) => state !== "is"))
        .map(({ row }) => row.element.toLowerCase()),
    );
    const isOther = (name) => !rows.has(name.toLowerCase());
    const { devices, wrong, missing } = connected(cell, level, look);
    sheet.check = {
      devices,
      isAll: !wrong.length && !missing.length,
      wrong: wrong.filter(({ name }) => isOther(name)),
      missing: missing.filter(isOther),
    };
    if (!look.edited || look.ours) {
      await this.note(
        sheet,
        sheet.plan.rows
          .filter(({ items }) => items.length && items.every(({ state }) => state === "is"))
          .map(({ row }) => row),
        !look.edited,
      );
    }
  }
  // The schematic has these rows. When it is saved, they are not different any more, and the
  // netlist that Virtuoso wrote gets them. The nets have the names from before in it, as on the
  // devices without a change: or one net would be two. And names that went from one device to
  // another are changed together: or two devices would have one name
  async note({ file, stamp, made, cell, level, put, done }, all, isSaved) {
    const parts = chainsOf(cell.rows).flatMap(({ rows }) =>
      rows.every((row) => all.includes(row)) ? [] : rows,
    );
    const rows = all.filter((row) => !parts.includes(row));
    const fresh = rows.filter((row) => !put.has(row));
    const { before } = netsOf(cell, level);
    const pins = new Map(
      before.size && fresh.length
        ? level.elements.map((one) => [
            low(one.name),
            one.pins.map(([, net]) => [net, before.get(low(net)) || net]),
          ])
        : [],
    );
    const picked = fresh.length
      ? await this.base.pick(
          file,
          fresh.map(({ element, was, is }) => ({
            cell: cell.cell || "",
            element,
            was,
            isGone: is === "gone",
            nets: pins.get(low(element)),
          })),
          stamp,
        )
      : undefined;
    for (const [k, one] of (picked || []).entries()) put.set(fresh[k], one);
    const left = rows.filter((row) => put.has(row) && !done.has(row));
    if (
      isSaved &&
      left.length &&
      (await this.base.done(
        file,
        left.map((row) => put.get(row)),
        made,
      ))
    ) {
      for (const row of left) done.add(row);
    }
  }
  // The designer has done it there by hand. When its name went from one device to another, that is
  // so for all of them. (Is one of these still to be changed from here, as far as is known? Then a
  // look tells how it is)
  async settle(id, element) {
    const sheet = this.sheets.find((one) => one.id === id);
    const isIt = (row) => row.element === element;
    if (!sheet) return;
    const rows = new Set([
      ...sheet.cell.rows.filter(isIt),
      ...chainsOf(sheet.cell.rows).flatMap(({ rows: all }) => (all.some(isIt) ? all : [])),
    ]);
    if (((sheet.plan || {}).rows || []).some((one) => rows.has(one.row) && has(one, "do"))) {
      return this.look();
    }
    await this.note(sheet, [...rows], true);
    this.say();
  }
  // What has to be done in a schematic. It can need symbols that nobody has looked at yet
  async plan({ cell, level, look, from, symbols, sim }, skip, over) {
    for (let k = 0; ; k++) {
      const plan = new Plan({ cell, level, look, origins: this.names, symbols, skip, over });
      const wanted = [...plan.wanted];
      if (!wanted.length || k === 5) return plan;
      const { symbols: found } = await this.virtuoso.symbols(
        from,
        wanted.map(([, one]) => one),
        sim,
      );
      wanted.forEach(([key], n) => {
        const [lib, name, view, box, body, pins, form] = found[n] || [];
        symbols[key] = lib ? { lib, cell: name, view, box, body, pins, form } : null;
      });
    }
  }

  // `skip`: { id of a schematic: the elements whose changes are left out }. `over`: the same for
  // those that go in although somebody has changed them in the schematic. The one with the cell
  // `last` comes last: then it is in front in Virtuoso. `isKept`: each one is checked and saved
  // then, if all of it went well. The answer is which ones were
  async change(skip = {}, last, { over = {}, isKept } = {}) {
    const ready = [];
    await this.work("change", async () => {
      for (const sheet of this.sheets
        .filter(({ plan, no }) => plan && !no)
        .sort((a, b) => (a.cell.definition === last) - (b.cell.definition === last))) {
        // (the netlist was read again: the designer has not seen what is to be done now)
        if (!this.sheets.includes(sheet)) break;
        const plan = await this.plan(sheet, skip[sheet.id], over[sheet.id]);
        const asks = ({ row, items }, ...states) =>
          items
            .filter(({ state }) => states.includes(state))
            .map(({ what, name }) => JSON.stringify([row.element, what, name]));
        const wanted = new Set(plan.rows.flatMap((one) => asks(one, "do")));
        if (!plan.steps.length) continue;
        this.at(sheet);
        sheet.plan = undefined; // (when the answer does not come, nobody knows how it is)
        const is = await this.virtuoso
          .change(sheet.from, plan.steps, [...plan.shown])
          .catch((e) => {
            if (e.isLost) this.hold(sheet); // (it can be done there)
            if (e.kind !== "line") throw e;
            return { state: "lost" }; // (another line leads there now)
          });
        if (is.state === "changed") this.hold(sheet);
        await this.lookAt(sheet, true);
        sheet.said = saidOf(
          is,
          sheet.no,
          is.state === "changed" && sheet.plan
            ? sheet.plan.rows
                .filter((one) => asks(one, "do", "other").some((ask) => wanted.has(ask)))
                .map(({ part, row }) => part || row.element)
            : [],
        );
        if (is.state === "changed" && (!sheet.said || sheet.said[0] === "note")) {
          ready.push(sheet.id);
        }
      }
      if (!isKept || !ready.length) return;
      this.atWork = "keep";
      await this.each(ready, (one) => this.keepOne(one));
    });
    return isKept ? ready : [];
  }
  hold(sheet) {
    const { id, name, from } = sheet;
    const one = this.unsaved.get(id) || { id, name, from, deck: this.netlist.deck, sheets: [] };
    if (!one.sheets.includes(sheet)) one.sheets.push(sheet);
    this.unsaved.set(id, one);
  }

  // `ids`: which ones of `unsaved`
  keep(ids) {
    return this.work("keep", () => this.each(ids, (one) => this.keepOne(one)));
  }
  back(ids) {
    return this.work("back", () => this.each(ids, (one) => this.backOne(one)));
  }
  async keepOne(one) {
    const is = await this.virtuoso.keep(one.from);
    if (is.state === "errors") {
      return [
        "error",
        `The check of Virtuoso finds ${some(is.errors, "error")}, so it is not saved`,
        marked(
          is.errors,
          "Correct it there, or discard the edits.",
          "Correct them there, or discard the edits.",
        ),
      ];
    }
    if (is.state === "failed") {
      return ["error", "Virtuoso did not save it", "Its main window says why."];
    }
    await this.over(one);
    return is.state === "saved" ? ["good", "It is checked and saved", ""] : undefined;
  }
  async backOne(one) {
    const is = await this.virtuoso.back(one.from);
    if (is.state === "failed") {
      return [
        "error",
        "Virtuoso did not discard the edits",
        "Choose Discard Edits in the menu File there, then look again.",
      ];
    }
    await this.over(one);
    return is.state === "back"
      ? ["good", "The edits are discarded", "The schematic is as it was saved."]
      : [
          "warning",
          "It was saved in Virtuoso meanwhile, so nothing is discarded",
          "Change the netlist back, and update the schematic again.",
        ];
  }
  async each(ids, act) {
    for (const one of [...this.unsaved.values()]) {
      if (ids && !ids.includes(one.id)) continue;
      this.at(one);
      const said = await act(one);
      const own = this.sheets.find(({ id }) => id === one.id);
      if (own) own.said = said;
      // (another netlist is open)
      else if (said && said[0] === "error") this.fault = [`${one.name}: ${said[1]}`, said[2]];
    }
  }
  // It is not open there with our change any more. Was that saved, or thrown away? The schematic
  // tells it. Of a netlist that was read again since then the differences were counted from a
  // schematic with that change: so it is compared once more
  async over({ id, deck, sheets }) {
    for (const sheet of sheets) await this.lookAt(sheet, true);
    if (deck !== this.netlist.deck || sheets.every((one) => this.sheets.includes(one))) return;
    await this.read(this.netlist);
    const own = this.sheets.find((one) => one.id === id && !one.why);
    if (own) await this.lookAt(own, true);
  }
  // Those that the designer has saved in Virtuoso itself, or closed without that. (After they have
  // saved it they can be at work in it: what is not saved then is theirs)
  async closed() {
    const all = [...this.unsaved.values()];
    const states = await this.virtuoso.states(all.map(({ from }) => from));
    return all.filter((_, k) => isClosed(states[k]));
  }
  // The designer comes back from Virtuoso. What is not saved can be saved there by now, or closed,
  // and a schematic that was looked at can be another one: then the list tells it without being
  // asked. So it does when nobody was there before and now there is somebody: the page looks as
  // soon as the fault is gone
  get isAlone() {
    return Boolean(this.away && this.away.isNobody);
  }
  async lookBack() {
    if (this.atWork) return;
    if (this.away) {
      const all = await this.virtuoso.all().catch(() => []);
      if (!all.length || this.atWork || !this.away) return;
      Object.assign(this, { fault: undefined, away: undefined });
      this.say();
    }
    const open = [...this.unsaved.values()];
    const looked = this.sheets.filter(({ id, plan }) => plan && !this.unsaved.has(id));
    if (!(open.length + looked.length) || this.atWork) return;
    const states = await this.virtuoso
      .states([...open, ...looked].map(({ from }) => from))
      .catch((e) => e);
    if (this.atWork) return;
    if (!Array.isArray(states)) {
      if (!states.kind) throw states;
      if (isGone(states)) await this.lose();
      return;
    }
    // (nothing tells that somebody has closed it there, or that it can be written now)
    const isOther = ({ look, no }, { isEdited, isOurs, saved }) =>
      saved !== look.saved ||
      isEdited !== look.edited ||
      isOurs !== look.ours ||
      (no && (look.lock || !look.writable));
    const over = open.filter((_, k) => isClosed(states[k]));
    const again = looked.filter((sheet, k) => isOther(sheet, states[open.length + k]));
    if (over.length + again.length) {
      await this.work("look", async () => {
        for (const one of over) await this.over(one);
        for (const sheet of again) {
          if (!this.sheets.includes(sheet)) break;
          sheet.said = undefined;
          await this.lookAt(sheet);
        }
      });
    }
  }
}
const isClosed = ({ isOpen, isEdited, isOurs }) => !isOpen || !isEdited || !isOurs;
// The netlister that has written a file
async function simOf(file) {
  const one = await fs.promises.open(file);
  const start = Buffer.alloc(4096);
  await one.read(start, 0, start.length, 0).finally(() => one.close());
  return /^\*+\s*auCdl\b/im.test(start.toString("latin1")) ? "auCdl" : "hspiceD";
}

module.exports = { Sync, simOf };
