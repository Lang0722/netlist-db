// A stand-in for Claude, on this machine: it gives the answers of the test, one for each question. An answer is a list of texts
// and of tools that it uses, `{ name, input }`.
const http = require("http");
const { properties: SETTINGS } = require("../package.json").contributes.configuration;

const MODELS = [SETTINGS["agent.model"].default, "claude-another-1"]; // the one that is set, and one to change to
const modelOf = (id) => {
  const yes = { supported: true };
  return { type: "model", id, display_name: id, created_at: "2026-01-01T00:00:00Z", max_input_tokens: 1000000, max_tokens: 128000, capabilities: { effort: { ...yes, low: yes, medium: yes, high: yes, xhigh: yes, max: yes }, thinking: { ...yes, types: { adaptive: yes, enabled: { supported: false } } } } };
};

// `asked`: the questions that came, each with its key
async function claude(t, ...answers) {
  const asked = [];
  let number = 0;
  const server = http.createServer(async (question, to) => {
    let text = "";
    for await (const part of question) text += part;
    if (question.url.startsWith("/v1/models")) {
      const one = MODELS.find((id) => question.url.endsWith(`/${id}`));
      return to.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify(one ? modelOf(one) : { data: MODELS.map(modelOf), has_more: false }));
    }
    asked.push({ ...JSON.parse(text), key: (question.headers.authorization || "").replace("Bearer ", "") });
    const blocks = answers.shift();
    if (!blocks) return to.writeHead(400, { "content-type": "application/json" }).end(JSON.stringify({ type: "error", error: { type: "invalid_request_error", message: "the test has no answer for this" } }));
    const say = (type, more) => to.write(`event: ${type}\ndata: ${JSON.stringify({ type, ...more })}\n\n`);
    to.writeHead(200, { "content-type": "text/event-stream" });
    say("message_start", { message: { id: "msg_1", type: "message", role: "assistant", model: MODELS[0], content: [], stop_reason: null, stop_sequence: null, usage: { input_tokens: 100, output_tokens: 1 } } });
    blocks.forEach((one, index) => {
      const isText = typeof one === "string";
      say("content_block_start", { index, content_block: isText ? { type: "text", text: "" } : { type: "tool_use", id: `use${++number}`, name: one.name, input: {} } });
      say("content_block_delta", { index, delta: isText ? { type: "text_delta", text: one } : { type: "input_json_delta", partial_json: JSON.stringify(one.input) } });
      say("content_block_stop", { index });
    });
    say("message_delta", { delta: { stop_reason: blocks.some((one) => one.name) ? "tool_use" : "end_turn", stop_sequence: null }, usage: { output_tokens: 50 } });
    say("message_stop", {});
    to.end();
  });
  await new Promise((done) => server.listen(0, "127.0.0.1", done));
  t.after(() => { server.close(); server.closeAllConnections(); });
  return { asked, answers, url: `http://127.0.0.1:${server.address().port}` };
}

module.exports = { claude, MODELS };
