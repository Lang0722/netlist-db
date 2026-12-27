// An agent for the tests: it says what it was told, and asks before it "changes a file". The protocol is that of agenttui.
const { eachLine, parse } = require("../lines");
const say = (type, more = {}, of = {}) => process.stdout.write(`${JSON.stringify({ id: "1", session_id: type === "session_configured" ? undefined : "s1", ...of, msg: { type, ...more } })}\n`);
process.stdout.write('{"id":"0","msg":null}\n5\nno JSON\n'); // (what is no message does no harm)
say("session_configured", { session_id: "s1", model: "none", cwd: process.cwd(), agent_name: "Test Agent" });
eachLine(process.stdin, (line) => {
  const op = parse(line);
  if (op.type === "user_input") {
    if (op.text === "attach") { // the same conversation again, with the turn that runs in it
      say("session_configured", { session_id: "s1", model: "none", cwd: process.cwd(), agent_name: "Test Agent", resumed: true });
      say("user_message", { message: op.text });
      say("task_started");
      return say("task_complete");
    }
    say("user_message", { message: op.text }); // (not every agent says that)
    say("task_started");
    if (op.text === "end") process.exit(3);
    if (op.text === "change") return say("apply_patch_approval_request", { call_id: "c1", changes: { "/tmp/a.sp": { type: "update", unified_diff: "--- a\n+++ b\n@@ -1 +1 @@\n-old text\n+new text\n" } }, reason: "to see it" });
    if (op.text === "wait") return;
    if (op.text === "choose") return say("selection_request", { id: "q1", title: "Which corner?", items: [{ name: "tt" }, { name: "ss" }] });
    if (op.text === "helpers") { // one asks, another one is done, and so is the turn of another conversation
      for (const thread_id of ["t1", "t2"]) { say("thread_started", { thread_id, nickname: thread_id }); say("task_started", {}, { thread_id }); }
      say("exec_approval_request", { call_id: "h1", command: ["true"] }, { thread_id: "t1" });
      say("task_complete", {}, { thread_id: "t2" });
      say("task_complete", {}, { session_id: "s0" });
      return say("exec_approval_request", { call_id: "s0-1", command: ["true"] }, { session_id: "s0" });
    }
    say("agent_message", { message: `I got: ${op.text}` });
    say("task_complete");
  } else if (op.type === "patch_approval") {
    say("agent_message", { message: `You said ${op.decision}` });
    say("task_complete");
  } else if (op.type === "selection_response") {
    say("agent_message", { message: `You took ${op.index}` });
    say("task_complete");
  } else if (op.type === "exec_approval") {
    say("task_complete", {}, { thread_id: "t1" });
    say("agent_message", { message: `The helper has heard ${op.decision}` });
    setTimeout(() => { say("task_complete"); say("task_started", {}, { thread_id: "t1" }); }, 300); // (a helper can go on alone)
  } else if (op.type === "interrupt") say("turn_aborted", { reason: "interrupted" });
  else if (op.type === "slash_command" && op.args === "end") process.exit(4); // (while it works)
  else if (op.type === "shutdown") process.exit(0);
});
process.stdin.on("end", () => process.exit(0));
