// What the history of the netlist gets to know of the agent (turns.js): the history here only writes down what it is told
const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("path");
const { turnsOf } = require("../turns");

// `log`: what the history was told, in order
function start(over = { texts: {} }) {
  const log = [], history = {
    command(about) { log.push(about); return (isTold) => log.push(`end ${about.text || "edit"}${isTold ? ", told" : ""}`); },
    turn({ turn }) { log.push("turn"); assert.ok(!isNaN(Date.parse(turn))); return async () => { log.push("over"); if (over instanceof Error) throw over; return over; }; },
  };
  return { log, turns: turnsOf({ circuit: { history }, files: { fullOf: (name) => path.resolve("/w", name) } }) };
}
const shell = (cmd, more = {}) => ({ type: "exec_command_begin", call_id: cmd, command: ["bash", "-c", cmd], ...more }), ended = (cmd) => ({ type: "exec_command_end", call_id: cmd });

test("a command is known with the question of the person, and with its own reason", async () => {
  const over = { words: ["R1 is gone"], texts: {} }, { log, turns } = start(over);
  turns.asks("Make it \n faster\n");
  turns.begin();
  turns.hear({ type: "exec_approval_request", call_id: "sed", command: ["sed"], reason: "Shorter devices\nas the plan says" });
  turns.hear(shell("sed"));
  turns.hear(ended("sed"));
  turns.hear(shell("cat ldo.sp", { parsed_cmd: [{ type: "read", name: "ldo.sp" }] })); // (it only looks)
  turns.hear(ended("cat ldo.sp"));
  turns.hear({ type: "exec_command_begin", call_id: "m", command: ["/usr/bin/make", "-j", "4"], parsed_cmd: [{ type: "unknown" }] });
  turns.asks("and smaller"); // (while it is at work)
  turns.hear({ type: "patch_apply_begin", call_id: "p", changes: { "ldo.sp": {} } });
  assert.equal(await turns.end(), over);
  const turn = log[1].turn, asked = "Make it \n faster";
  assert.deepEqual(log, ["turn", { turn, asked, title: "Shorter devices", text: "$ sed" }, "end $ sed", { turn, asked, text: "$ /usr/bin/make -j 4" }, { turn, asked: `${asked}\n\nand smaller`, title: undefined }, "end $ /usr/bin/make -j 4", "end edit", "over"]); // (what has no end is over with the turn)
});

test("who writes a file, and why", async () => {
  const { turns } = start(), { title, text, turn, asked, by } = turns.who("/w/a.sp", "A wider device\n\nIt has to carry 2 mA.\n");
  assert.deepEqual([by, title, text, turn, asked, turns.reasonOf("/w/a.sp")], ["agent", "A wider device", "It has to carry 2 mA.", undefined, undefined, "A wider device"]); // (an agent that runs elsewhere has no turn here)
  turns.asks("x".repeat(500));
  turns.begin();
  assert.deepEqual([turns.reasonOf("/w/b.sp"), turns.who("/w/b.sp").title, turns.who("/w/b.sp").asked], [undefined, undefined, `${"x".repeat(400)} …`]);
  await turns.end();
  assert.equal(turns.reasonOf("/w/a.sp"), undefined);
  // the next question is another one
  turns.asks("And now?");
  turns.begin();
  assert.equal(turns.who("/w/b.sp").asked, "And now?");
});

// So what somebody else writes at that time is not taken for its work
test("an edit of which each file was told is no command any more when it is over", () => {
  const { log, turns } = start(), edit = (...names) => { turns.hear({ type: "patch_apply_begin", call_id: "p", changes: Object.fromEntries(names.map((name) => [name, {}])) }); return () => turns.hear({ type: "patch_apply_end", call_id: "p", success: true }); };
  turns.begin();
  const ends = edit("ldo.sp");
  turns.who("/w/ldo.sp");
  ends();
  edit("/w/ldo.sp", "tb.sp")();
  assert.deepEqual(log.filter((one) => typeof one === "string"), ["turn", "end edit, told", "end edit"]);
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
