// An agent for the tests: it says what it was told, and asks before it "changes a file". The protocol is that of agenttui.
const { eachLine, parse } = require("../lines");
const say = (type, more = {}) => process.stdout.write(`${JSON.stringify({ id: "1", session_id: type === "session_configured" ? undefined : "s1", msg: { type, ...more } })}\n`);
say("session_configured", { session_id: "s1", model: "none", cwd: process.cwd(), agent_name: "Test Agent" });
eachLine(process.stdin, (line) => {
  const op = parse(line);
  if (op.type === "user_input") {
    say("task_started");
    if (op.text === "end") process.exit(3);
    if (op.text === "change") return say("apply_patch_approval_request", { call_id: "c1", changes: { "/tmp/a.sp": { type: "update", unified_diff: "--- a\n+++ b\n@@ -1 +1 @@\n-old text\n+new text\n" } }, reason: "to see it" });
    if (op.text === "wait") return;
    say("agent_message", { message: `I got: ${op.text}` });
    say("task_complete");
  } else if (op.type === "patch_approval") {
    say("agent_message", { message: `You said ${op.decision}` });
    say("task_complete");
  } else if (op.type === "interrupt") say("turn_aborted", { reason: "interrupted" });
  else if (op.type === "shutdown") process.exit(0);
});
process.stdin.on("end", () => process.exit(0));
