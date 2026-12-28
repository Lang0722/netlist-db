// What the programs of the agent start with: which one it is, the settings of the person, the environment, and the key for Claude.
const vscode = require("vscode");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { fail } = require("./boxes");
const { clean, ownName, privateFolder } = require("./lines");

const KEY = "anthropicKey";
const setting = (name) => vscode.workspace.getConfiguration("agent").get(name);
const environment = () => Object.fromEntries(Object.entries(process.env).filter(([name]) => !/^(ELECTRON_|VSCODE_)/.test(name)));
// The user's own agent, in place of the one in harness/. (To ship another one with the program, give its command here if the
// setting is empty: HANDOVER-cli-tui-backend.md)
const ownCommand = () => (setting("command").length ? setting("command") : undefined), isOwn = () => Boolean(ownCommand());

function setupOf({ context, files, view }) {
  const programs = { agent: context.asAbsolutePath("bin/circuit-agent"), page: context.asAbsolutePath("bin/agenttui") };
  const folder = privateFolder(), base = path.join(folder, ownName()), socket = `${base}.tools.sock`, settings = `${base}.settings.json`;
  let pages = 0; // how many conversations had a socket of their own
  clean(folder);

  function writeSettings() {
    const set = {
      model: setting("model").trim() || undefined, effort: setting("effort"), baseUrl: setting("baseUrl").trim() || undefined, commands: setting("commands"),
      approval: setting("approval"), trusted: vscode.workspace.isTrusted, mcpServers: setting("servers"), cwd: files.folder(), workbench: socket,
    };
    fs.writeFileSync(settings, JSON.stringify(set), { mode: 0o600 });
    return settings;
  }
  async function agentEnvironment() {
    const env = environment(), proxy = vscode.workspace.getConfiguration("http").get("proxy");
    if (proxy && !env.HTTPS_PROXY && !env.https_proxy) env.HTTPS_PROXY = proxy;
    if (isOwn()) return { ...env, CIRCUIT_WORKBENCH: socket, CIRCUIT_AGENT: programs.agent }; // (for its tools: `$CIRCUIT_AGENT mcp`)
    const key = await context.secrets.get(KEY);
    return key ? { ...env, ANTHROPIC_API_KEY: key } : env;
  }

  // (of `ant auth login` there is a folder; whether that is still good shows the first question)
  const hasKey = async () => isOwn() || Boolean(setting("baseUrl") || process.env.ANTHROPIC_API_KEY || process.env.ANTHROPIC_AUTH_TOKEN || (await context.secrets.get(KEY)) || fs.existsSync(path.join(process.env.XDG_CONFIG_HOME || path.join(os.homedir(), ".config"), "anthropic")));
  // Asks the person for a key. Answers whether there is a new one
  async function askKey() {
    const where = setting("baseUrl") || "https://api.anthropic.com";
    const key = await vscode.window.showInputBox({
      title: "The Key for Claude", password: true, ignoreFocusOut: true, placeHolder: "sk-ant-…",
      prompt: `An API key of the Claude Console (console.anthropic.com). It is kept in the secret store of this computer. What the agent reads of your netlists goes to ${where}.`,
      validateInput: (text) => (/\s/.test(text.trim()) ? "A key has no spaces" : undefined),
    });
    if (!key || !key.trim()) return false;
    try {
      await context.secrets.store(KEY, key.trim());
      return true;
    } catch (e) {
      fail(`The key could not be kept: ${e.message}. Start the program with ANTHROPIC_API_KEY set instead.`);
      return false;
    }
  }

  return {
    programs, socket, agentEnvironment, isOwn, hasKey, askKey,
    pageSocket: () => `${base}.${++pages}.tui.sock`,
    pageEnvironment: () => ({ ...environment(), TERM: "xterm-256color", COLORTERM: "truecolor", TERM_PROGRAM: "vscode", TERM_PROGRAM_VERSION: vscode.version }),
    dropKey: () => context.secrets.delete(KEY),
    command: () => ownCommand() || [programs.agent, "serve", writeSettings()],
    completer: () => [programs.agent, "complete", writeSettings()],
    missing: () => (isOwn() ? undefined : Object.values(programs).find((file) => !fs.existsSync(file))), // the plugin was built without this program
    // The line at the top of the page: there is no key, or this is wrong with it
    async notice(why) {
      if (!why && (await hasKey())) return view.tell("notice", {});
      view.tell("notice", { text: why && !why.startsWith("There is no key") ? why.replace(/ Set another one .*/, "") : "The agent has no key for Claude yet.", acts: [["Set the key", "key", "Ask for an API key, and keep it on this computer"], ["Settings", "settings"]] });
    },
    dispose: () => fs.rmSync(settings, { force: true }),
  };
}

module.exports = { setupOf, setting };
