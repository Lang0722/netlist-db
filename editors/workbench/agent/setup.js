// What the programs of the agent start with: which one it is, the settings of the person, the
// environment, and where the model is, with the key for it.
const vscode = require("vscode");
const { execFile } = require("child_process");
const fs = require("fs");
const path = require("path");
const { clean, ownName, parse, privateFolder } = require("./lines");

const existing = (file) => (fs.existsSync(file) ? file : undefined);
const configuration = () => vscode.workspace.getConfiguration("agent");
const setting = (name) => configuration().get(name);
const environment = () =>
  Object.fromEntries(
    Object.entries(process.env).filter(([name]) => !/^(ELECTRON_|VSCODE_)/.test(name)),
  );
// The user's own agent, in place of the one in harness/. (To ship another one with the program,
// give its command here if the setting is empty: HANDOVER-cli-tui-backend.md)
const ownCommand = () => (setting("command").length ? setting("command") : undefined);
const isOwn = () => Boolean(ownCommand());

// The address of the server that has the model, as somebody wrote it, and the name of the server in
// it. (harness/model.go reads the rest)
const address = () => setting("baseUrl").trim() || process.env.OPENAI_BASE_URL || "";
const serverOf = (text) =>
  text
    .trim()
    .replace(/^\w+:\/\//, "")
    .split("/")[0]
    .replace(/^.*@/, "")
    .toLowerCase(); // (without a user and their password)
const secretOf = (server) => `key for ${server}`;

// Does a message of the agent (harness/failures.go) speak of our commands and settings? They are
// what helps then
const namesUs = (message) => message.includes("“Agent: ");
// its first sentence says what is wrong
const firstOf = (message) => /^.*?[.!?](?=\s|$)/.exec(message)?.[0] || message;

function setupOf({ context, files, view }) {
  const programs = {
    agent: context.asAbsolutePath("bin/circuit-agent"),
    page: context.asAbsolutePath("bin/agenttui"),
  };
  // The parser of simulation results, a server on MCP of its own (harness/parser.go). Without it
  // the rest works, too
  const parser = existing(context.asAbsolutePath("bin/results/srp-mcp"));
  const skills = context.asAbsolutePath("skills"); // (harness/skills.go)
  const folder = privateFolder();
  const base = path.join(folder, ownName());
  const socket = `${base}.tools.sock`;
  const settings = `${base}.settings.json`;
  let pages = 0; // how many conversations had a socket of their own
  let isKeeping = false;
  clean(folder);

  function writeSettings() {
    const set = {
      model: setting("model").trim() || undefined,
      effort: setting("effort"),
      commands: setting("commands"),
      approval: setting("approval"),
      trusted: vscode.workspace.isTrusted,
      mcpServers: setting("servers"),
      cwd: files.folder(),
      workbench: socket,
      results: parser && path.dirname(parser),
      skills,
    };
    fs.writeFileSync(settings, JSON.stringify(set), { mode: 0o600 });
    return settings;
  }

  // Each key is for one server, and goes to no other. The one of the environment is for the address
  // there, or else for OpenAI: so the programs have it that brought these names
  async function keyFor(server) {
    const { OPENAI_API_KEY, OPENAI_BASE_URL } = process.env;
    return (
      (await context.secrets.get(secretOf(server))) ||
      (server === serverOf(OPENAI_BASE_URL || "api.openai.com") ? OPENAI_API_KEY : undefined)
    );
  }
  const forServer = (at, key) => ({ ...withProxy(), OPENAI_BASE_URL: at, OPENAI_API_KEY: key });
  function withProxy() {
    const env = environment();
    const proxy = vscode.workspace.getConfiguration("http").get("proxy");
    for (const name of ["HTTPS_PROXY", "HTTP_PROXY"]) {
      if (proxy && !env[name] && !env[name.toLowerCase()]) env[name] = proxy;
    }
    return env;
  }
  // The address and its key are read together. (While the key is looked up, the person can choose
  // another server)
  async function agentEnvironment() {
    if (isOwn()) {
      return {
        ...withProxy(),
        CIRCUIT_WORKBENCH: socket,
        CIRCUIT_AGENT: programs.agent,
        CIRCUIT_SKILLS: skills,
        ...(parser && { CIRCUIT_RESULTS: parser }),
      };
    } // (for its tools: `$CIRCUIT_AGENT mcp`, `$CIRCUIT_RESULTS`)
    const at = address();
    return forServer(at, await keyFor(serverOf(at)));
  }
  const isConnected = () => isOwn() || Boolean(address());

  return {
    programs,
    parser,
    socket,
    agentEnvironment,
    address,
    isConnected,
    isOwn,
    keyFor,
    pageSocket: () => `${base}.${++pages}.tui.sock`,
    pageEnvironment: () => ({
      ...environment(),
      TERM: "xterm-256color",
      COLORTERM: "truecolor",
      TERM_PROGRAM: "vscode",
      TERM_PROGRAM_VERSION: vscode.version,
    }),
    command: () => ownCommand() || [programs.agent, "serve", writeSettings()],
    completer: () => [programs.agent, "complete", writeSettings()],
    missing: () =>
      // the plugin was built without this program
      isOwn() ? undefined : Object.values(programs).find((file) => !fs.existsSync(file)),

    // What a server says about its models: `{ address, models, error, wantsKey }`. The program of
    // the agent asks, so that what is reached now is reached later, too
    look: (at, key) =>
      new Promise((done) =>
        execFile(
          programs.agent,
          ["models"],
          { env: forServer(at, key), timeout: 20000 },
          (e, out) => done({ models: [], error: e && e.message, ...parse(out) }),
        ),
      ),
    // From now on this is where the model is. `model`: "": the first one of the server
    async keep({ address: at, key, model }) {
      isKeeping = true;
      try {
        if (key) await context.secrets.store(secretOf(serverOf(at)), key);
        for (const [name, value] of [
          ["model", model],
          ["baseUrl", at],
        ]) {
          await configuration().update(name, value || undefined, vscode.ConfigurationTarget.Global);
        }
      } finally {
        isKeeping = false;
      }
    },
    get isKeeping() {
      return isKeeping;
    },
    // Forgets the key for the server of now. Answers its name if there was one
    async dropKey() {
      const server = serverOf(address());
      const had = await context.secrets.get(secretOf(server));
      await context.secrets.delete(secretOf(server));
      return had && server;
    },
    // The line at the top of the page: there is no model, or this is wrong with the way to it
    notice(why) {
      if (!why && isConnected()) return view.tell("notice", {});
      view.tell("notice", {
        text: why ? firstOf(why) : "The agent does not know yet where its model is.",
        acts: [
          ["Connect a model", "connect", "Say where the model is, and give the key for it"],
          ["Settings", "settings"],
        ],
      });
    },
    dispose: () => fs.rmSync(settings, { force: true }),
  };
}

module.exports = { setupOf, setting, serverOf, namesUs, firstOf };
