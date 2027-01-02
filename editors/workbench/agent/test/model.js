// A stand-in for a server with a model, on this machine: it speaks the API that OpenAI began ("chat
// completions"), and gives the answers of the test, one for each question. An answer is a list of
// texts and of tools that it uses, `{ name, input }`.
const http = require("http");

const MODELS = ["big-model", "other-model"]; // the first one answers if nobody has chosen

// `asked`: the questions that came, each with its key. `wants`: only this key is good. `models`:
// what the server has, and tells when `isReady` is true; `looked`: how often it was asked for them
async function serve(t, ...answers) {
  const asked = [];
  let number = 0;
  const server = http.createServer(async (question, to) => {
    let text = "";
    for await (const part of question) text += part;
    const key = (question.headers.authorization || "").replace("Bearer ", "");
    const give = (status, what) =>
      to.writeHead(status, { "content-type": "application/json" }).end(JSON.stringify(what));
    if (one.wants && key !== one.wants) {
      return give(401, { error: { message: "This is not the key" } });
    }
    if (question.url === "/v1/models") one.looked++;
    if (question.url === "/v1/models") {
      return (
        one.isReady && give(200, { data: one.models.map((id) => ({ id, max_model_len: 1000000 })) })
      );
    }
    asked.push({ ...JSON.parse(text), key });
    const parts = answers.shift();
    if (!parts) return give(400, { error: { message: "the test has no answer for this" } });
    to.writeHead(200, { "content-type": "text/event-stream" });
    const say = (what) => to.write(`data: ${JSON.stringify(what)}\n\n`);
    const piece = (delta, reason = null) =>
      say({ choices: [{ index: 0, delta, finish_reason: reason }] });
    const calls = parts.filter((part) => part.name);
    for (const part of parts) {
      piece(
        typeof part === "string"
          ? { content: part }
          : {
              tool_calls: [
                {
                  index: calls.indexOf(part),
                  id: `use${++number}`,
                  type: "function",
                  function: { name: part.name, arguments: JSON.stringify(part.input) },
                },
              ],
            },
      );
    }
    piece({}, calls.length ? "tool_calls" : "stop");
    say({ choices: [], usage: { prompt_tokens: 100, completion_tokens: 50 } });
    to.end("data: [DONE]\n\n");
  });
  await new Promise((done) => server.listen(0, "127.0.0.1", done));
  t.after(() => {
    server.close();
    server.closeAllConnections();
  });
  const one = {
    asked,
    answers,
    models: MODELS,
    looked: 0,
    isReady: true,
    wants: "",
    url: `http://127.0.0.1:${server.address().port}`,
  };
  return one;
}

module.exports = { serve, MODELS };
