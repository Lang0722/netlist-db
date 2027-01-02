// What the history of the netlist gets to know of the agent (turns.js): the history here only
// writes down what it is told
const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("path");
const { turnsOf } = require("../turns");

// `log`: what the history was told, in order
function start(over = { texts: {} }) {
  const log = [];
  const history = {
    command(about) {
      log.push(about);
      return (isTold) => log.push(`end ${about.text || "edit"}${isTold ? ", told" : ""}`);
    },
    turn({ turn }) {
      log.push("turn");
      assert.ok(!isNaN(Date.parse(turn)));
      return async () => {
        log.push("over");
        if (over instanceof Error) throw over;
        return over;
      };
    },
  };
  const openNew = async (files) => void log.push(`new ${files}`);
  const view = {
    keepKeys: (act) => {
      log.push("the keyboard stays");
      return act();
    },
  };
  return {
    log,
    turns: turnsOf({
      circuit: { history, openNew },
      files: { fullOf: (name) => path.resolve("/w", name) },
      view,
    }),
  };
}
const shell = (cmd, more = {}) => ({
  type: "exec_command_begin",
  call_id: cmd,
  command: ["bash", "-c", cmd],
  ...more,
});
const ended = (cmd) => ({ type: "exec_command_end", call_id: cmd });

test("a command is known with the question of the person, and with its own reason", async () => {
  const over = { words: ["R1 is gone"], texts: {} };
  const { log, turns } = start(over);
  turns.asks("Make it \n faster\n");
  turns.begin();
  turns.hear({
    type: "exec_approval_request",
    call_id: "sed",
    command: ["sed"],
    reason: "Shorter devices\nas the plan says",
  });
  turns.hear(shell("sed"));
  turns.hear(ended("sed"));
  // (it only looks)
  turns.hear(shell("cat ldo.sp", { parsed_cmd: [{ type: "read", name: "ldo.sp" }] }));
  turns.hear(ended("cat ldo.sp"));
  turns.hear({
    type: "exec_command_begin",
    call_id: "m",
    command: ["/usr/bin/make", "-j", "4"],
    parsed_cmd: [{ type: "unknown" }],
  });
  turns.asks("and smaller"); // (while it is at work)
  turns.hear({ type: "patch_apply_begin", call_id: "p", changes: { "ldo.sp": {} } });
  assert.equal(await turns.end(), over);
  const turn = log[1].turn;
  const asked = "Make it \n faster";
  assert.deepEqual(log, [
    "turn",
    { turn, asked, title: "Shorter devices", text: "$ sed" },
    "end $ sed",
    { turn, asked, text: "$ /usr/bin/make -j 4" },
    { turn, asked: `${asked}\n\nand smaller`, title: undefined },
    "end $ /usr/bin/make -j 4",
    "end edit",
    "over",
  ]); // (what has no end is over with the turn)
});

test("who writes a file, and why", async () => {
  const { turns } = start();
  const { title, text, turn, asked, by } = turns.who(
    "/w/a.sp",
    "A wider device\n\nIt has to carry 2 mA.\n",
  );
  assert.deepEqual(
    [by, title, text, turn, asked, turns.reasonOf("/w/a.sp")],
    ["agent", "A wider device", "It has to carry 2 mA.", undefined, undefined, "A wider device"],
  ); // (an agent that runs elsewhere has no turn here)
  turns.asks("x".repeat(500));
  turns.begin();
  assert.deepEqual(
    [turns.reasonOf("/w/b.sp"), turns.who("/w/b.sp").title, turns.who("/w/b.sp").asked],
    [undefined, undefined, `${"x".repeat(400)} …`],
  );
  await turns.end();
  assert.equal(turns.reasonOf("/w/a.sp"), undefined);
  // the next question is another one
  turns.asks("And now?");
  turns.begin();
  assert.equal(turns.who("/w/b.sp").asked, "And now?");
});

// So what somebody else writes at that time is not taken for its work
test("an edit of which each file was told is no command any more when it is over", () => {
  const { log, turns } = start();
  const edit = (...names) => {
    turns.hear({
      type: "patch_apply_begin",
      call_id: "p",
      changes: Object.fromEntries(names.map((name) => [name, {}])),
    });
    return () => turns.hear({ type: "patch_apply_end", call_id: "p", success: true });
  };
  turns.begin();
  const ends = edit("ldo.sp");
  turns.who("/w/ldo.sp");
  ends();
  edit("/w/ldo.sp", "tb.sp")();
  assert.deepEqual(
    log.filter((one) => typeof one === "string"),
    ["turn", "end edit, told", "end edit"],
  );
});

test("what the person types as a command is theirs", () => {
  const { log, turns } = start();
  turns.hear(shell("vi ldo.sp", { source: "user_shell" }));
  turns.hear(ended("vi ldo.sp"));
  turns.hear(ended("another one")); // (nobody knows it)
  assert.deepEqual(log, [{ by: "hand", text: "$ vi ldo.sp" }, "end $ vi ldo.sp"]);
});

test("the end of a turn that nobody knows, or that the circuit plugin cannot tell", async () => {
  assert.equal(start().turns.end(), undefined);
  const { turns } = start(new Error("the history is gone"));
  turns.begin();
  assert.equal(await turns.end(), undefined);
});

test("what is new is shown at the end, unless the person was asked about it or the netlist that is open has changed, too", async () => {
  const over = { texts: {} };
  const { log, turns } = start(over);
  const ends = async () => {
    await turns.end();
    await new Promise(setImmediate);
    return log.splice(0).filter((one) => /^(new|the keyboard)/.test(one));
  };
  const writes = (changes, more = { auto_approved: true }) => {
    turns.hear({ type: "patch_apply_begin", call_id: "p", changes, ...more });
    turns.hear({ type: "patch_apply_end", call_id: "p", success: true });
  };
  const add = { type: "add", content: "" };
  const update = { type: "update", unified_diff: "" };
  turns.begin();
  writes({ "opamp.sp": add });
  writes({ "opamp.sp": update, "old.sp": update });
  writes({ "/w/tb.sp": add });
  assert.deepEqual(await ends(), ["the keyboard stays", "new /w/opamp.sp,/w/tb.sp"]);
  turns.begin();
  writes({ "seen.sp": add }, {});
  assert.deepEqual(await ends(), []);
  turns.begin();
  writes({ "try.sp": add });
  over.texts = { "/w/ldo.sp": update };
  assert.deepEqual(await ends(), []);
  over.texts = {};
  turns.begin();
  assert.deepEqual(await ends(), []); // (that was for the question before)
  // the agent is at work again before it can be shown
  turns.begin();
  writes({ "late.sp": add });
  const first = turns.end();
  turns.begin();
  await first;
  assert.deepEqual(await ends(), ["the keyboard stays", "new /w/late.sp"]);
});
