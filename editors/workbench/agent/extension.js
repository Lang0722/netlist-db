// An agent beside the circuit: it explains the netlist that is open, and writes in it. This file joins its page (media/page.js),
// its programs (talk.js, harness/), and the circuit plugin, whose questions it can ask (tools.js).
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { answerAt, clean, privateFolder } = require("./lines");
const { changed } = require("./change");
const { Completer, spotOf } = require("./complete");
const { talk } = require("./talk");
const { namesOf } = require("./names");
const { newsOf, toolsOf } = require("./tools");

const KEY = "anthropicKey", NETLIST = { language: "spice" }, SCHEME = "agent-change";
const KEPT = 4 * 2 ** 20; // letters of the terminal, for a page that begins anew
const join = (above, name) => (above ? `${above}.${name}` : name);
// A box shows one line of its text only, unless it has a button. So a longer text gets one: all of it can be read
const box = (kind) => (text, ...buttons) => vscode.window[kind](text, ...(buttons.length || text.length < 55 ? buttons : ["OK"]));
const [inform, warn, fail] = ["showInformationMessage", "showWarningMessage", "showErrorMessage"].map(box);

async function activate(context) {
  const circuit = vscode.extensions.getExtension("netlist-db.circuit").exports;
  const setting = (name) => vscode.workspace.getConfiguration("agent").get(name);
  const programs = { agent: context.asAbsolutePath("bin/circuit-agent"), page: context.asAbsolutePath("bin/agenttui") };
  const folderOfAll = privateFolder(), base = path.join(folderOfAll, String(process.pid)), files = { tools: `${base}.tools.sock`, settings: `${base}.settings.json` };
  clean(folderOfAll);
  context.subscriptions.push({ dispose() { if (one) one.dispose(); completer.dispose(); fs.rmSync(files.settings, { force: true }); } });

  // The folder where the agent works: that of the window, else that of the netlist. An earlier conversation has its own, and
  // `/cd` goes to another
  let folder;
  function folderNow() {
    const [open] = vscode.workspace.workspaceFolders || [], now = circuit.state();
    return open && open.uri.scheme === "file" ? open.uri.fsPath : now ? path.dirname(now.deck) : os.homedir();
  }

  // ------------------------------------------------------- what the agent asks the window

  const tools = toolsOf(circuit, () => folder || folderNow()), names = namesOf(circuit, tools);
  const documentOf = (file) => vscode.workspace.textDocuments.find((one) => one.uri.scheme === "file" && one.uri.fsPath === file && !one.isClosed);
  const isPart = (file) => { const now = circuit.state(); return Boolean(now && now.files.includes(file)); };
  const hasTab = (file) => vscode.window.tabGroups.all.some(({ tabs }) => tabs.some(({ input }) => input instanceof vscode.TabInputText && input.uri.scheme === "file" && input.uri.fsPath === file));
  const checks = async (file) => (isPart(file) ? circuit.ask("checks") : undefined);

  // The text where the user is, or was before they went to another page
  let lastText;
  const textNow = () => vscode.window.activeTextEditor || vscode.window.visibleTextEditors.find((one) => one === lastText);
  function cursor() {
    const editor = textNow();
    if (!editor || editor.document.uri.scheme !== "file") return undefined;
    const { document, selection } = editor, { line } = selection.active;
    return { file: document.uri.fsPath, line: line + 1, text: document.lineAt(line).text, isDirty: document.isDirty, ...(selection.isEmpty ? {} : { from: selection.start.line + 1, to: selection.end.line + 1 }) };
  }

  const before = new Map(); // what the checks said of a file before the agent wrote it
  async function news(file) {
    const was = before.get(file);
    before.delete(file);
    newShown = showNew(file).catch(() => {});
    if (!isPart(file)) return "The netlist that is open does not use this file.";
    const why = await circuit.read();
    if (why) return `The netlist cannot be read now: ${why}`;
    const now = await circuit.ask("checks");
    return was && !was.error && !now.error ? newsOf(was, now) : "";
  }
  // A file that is open is changed in the editor: so the user can undo it, and keeps edits that are not saved
  async function write({ path: file, text }) {
    before.set(file, await checks(file));
    const document = documentOf(file);
    if (!document) return { done: false };
    const old = document.getText(), wasDirty = document.isDirty, most = Math.min(old.length, text.length);
    let [start, end] = [0, 0]; // only what is different, or the cursor would go to the end
    while (start < most && old[start] === text[start]) start++;
    while (end < most - start && old[old.length - 1 - end] === text[text.length - 1 - end]) end++;
    const edit = new vscode.WorkspaceEdit();
    edit.replace(document.uri, new vscode.Range(document.positionAt(start), document.positionAt(old.length - end)), text.slice(start, text.length - end));
    if (!(await vscode.workspace.applyEdit(edit))) throw new Error("the editor did not take the change");
    if (wasDirty) return { done: true, note: "The person has changes in this file that are not saved, so it was not saved now either. The circuit tools see it as it was, until the person saves it." };
    if (!(await document.save())) return { done: true, note: "The change is in the editor, but the file could not be saved." };
    return { done: true, note: await news(file) };
  }

  const ANSWERS = {
    tools: () => ({ about: tools.about, tools: tools.tools, prompts: tools.prompts }),
    call: ({ name, arguments: given }) => keepKeys(() => tools.call(name, given)),
    context: () => ({ text: tools.context(cursor()) }),
    read({ path: file }) { const document = documentOf(file); return document ? { text: document.getText() } : {}; },
    has: ({ path: file }) => ({ has: isPart(file) || hasTab(file) }), // so the agent can read it without a question, wherever it is
    write, changed: async ({ path: file }) => ({ note: await news(file) }),
  };
  const isServed = answerAt(files.tools, (question) => { if (!(question.ask in ANSWERS)) throw new Error(`there is no question ${question.ask}`); return ANSWERS[question.ask](question); })
    .then((one) => context.subscriptions.push(one), (e) => warn(`The agent cannot ask about the circuit: ${e.message}`));

  // What is shown for the agent, or for a link on its page, leaves the keyboard where the person has it
  let keeping = 0, typed = 0; // how much of that is being shown now; when the person was last on the page of the agent
  const leaveKeys = () => circuit.leaveKeys(keeping ? Infinity : typed);
  async function keepKeys(act) {
    const had = hasKeys, began = Date.now();
    keeping++;
    leaveKeys();
    try {
      return await act();
    } finally {
      keeping--;
      leaveKeys();
      if (had && page && Date.now() - began < 1000) page.show(false); // (VS Code can take it. After a longer time the person can be elsewhere)
    }
  }
  function isTyping() {
    typed = Date.now();
    leaveKeys();
  }

  // ----------------------------------------------------------------------- the key

  const environment = () => Object.fromEntries(Object.entries(process.env).filter(([name]) => !/^(ELECTRON_|VSCODE_)/.test(name)));
  // The user's own agent, in place of the one in harness/. (To ship another one with the program, give its command here if the
  // setting is empty: HANDOVER-cli-tui-backend.md)
  const ownCommand = () => (setting("command").length ? setting("command") : undefined), isOwn = () => Boolean(ownCommand());
  async function agentEnvironment() {
    const env = environment(), proxy = vscode.workspace.getConfiguration("http").get("proxy");
    if (proxy && !env.HTTPS_PROXY && !env.https_proxy) env.HTTPS_PROXY = proxy;
    if (isOwn()) return { ...env, CIRCUIT_WORKBENCH: files.tools, CIRCUIT_AGENT: programs.agent }; // (for its tools: `$CIRCUIT_AGENT mcp`)
    const key = await context.secrets.get(KEY);
    return key ? { ...env, ANTHROPIC_API_KEY: key } : env;
  }
  // (of `ant auth login` there is a folder; whether that is still good shows the first question)
  const hasKey = async () => isOwn() || Boolean(setting("baseUrl") || process.env.ANTHROPIC_API_KEY || process.env.ANTHROPIC_AUTH_TOKEN || (await context.secrets.get(KEY)) || fs.existsSync(path.join(process.env.XDG_CONFIG_HOME || path.join(os.homedir(), ".config"), "anthropic")));
  async function setKey() {
    const where = setting("baseUrl") || "https://api.anthropic.com";
    const key = await vscode.window.showInputBox({
      title: "The Key for Claude", password: true, ignoreFocusOut: true, placeHolder: "sk-ant-…",
      prompt: `An API key of the Claude Console (console.anthropic.com). It is kept in the secret store of this computer. What the agent reads of your netlists goes to ${where}.`,
      validateInput: (text) => (/\s/.test(text.trim()) ? "A key has no spaces" : undefined),
    });
    if (!key || !key.trim()) return;
    try {
      await context.secrets.store(KEY, key.trim());
    } catch (e) {
      return fail(`The key could not be kept: ${e.message}. Start the program with ANTHROPIC_API_KEY set instead.`);
    }
    await renew();
    inform("The agent has its key now.");
  }
  async function removeKey() {
    await context.secrets.delete(KEY);
    await renew();
    inform("The key of the agent is removed.");
  }

  function writeSettings() {
    const mode = setting("approval"), set = {
      model: setting("model").trim() || undefined, effort: setting("effort"), baseUrl: setting("baseUrl").trim() || undefined, commands: setting("commands"),
      approval: mode === "edit" && !vscode.workspace.isTrusted ? "ask" : mode, mcpServers: setting("servers"), cwd: folder || folderNow(), workbench: files.tools,
    };
    fs.writeFileSync(files.settings, JSON.stringify(set), { mode: 0o600 });
    return files.settings;
  }

  // ------------------------------------------------------------------ the conversation

  let page, pageSize, isHere = false, hasKeys = false, wantsKeys = false; // the view, the size of its terminal, its page is there, it has the keyboard, or gets it then
  let one, kept = "", hasSaid = false, beginning = 0; // the conversation, what its terminal shows, something was said in it
  const queue = []; // messages for it, until it is there
  const tell = (type, more) => page && isHere && page.webview.postMessage({ type, ...more });

  function out(text) {
    kept += text;
    const clear = kept.lastIndexOf("\x1b[3J"); // (then all of it is written again)
    if (clear > 0) kept = kept.slice(clear);
    if (kept.length > KEPT) kept = kept.slice(kept.indexOf("\n", kept.length - KEPT) + 1);
    tell("out", { text });
  }
  // `earlier`: the list of the saved conversations comes first, or the one with this id
  async function begin(earlier) {
    const mine = ++beginning;
    if (one) one.dispose();
    one = undefined;
    kept = "";
    hasSaid = false;
    waiting(0);
    tell("clear");
    tell("begin");
    await isServed;
    const agentEnv = await agentEnvironment();
    if (mine !== beginning || !pageSize) return;
    folder = folderNow();
    const missing = isOwn() ? undefined : Object.values(programs).find((file) => !fs.existsSync(file));
    if (missing) return over(`${missing} is not there: this plugin was built without its programs (see editors/workbench/build.sh)`);
    const own = (one = talk({
      tools: programs, socket: `${base}.${mine}.tui.sock`, cwd: folder, size: pageSize, earlier, agentEnv,
      command: ownCommand() || [programs.agent, "serve", writeSettings()],
      env: { ...environment(), TERM: "xterm-256color", COLORTERM: "truecolor", TERM_PROGRAM: "vscode", TERM_PROGRAM_VERSION: vscode.version },
      tell: Object.fromEntries(Object.entries({ out, asks, answered, busy, event, over }).map(([name, act]) => [name, (...all) => own === one && act(...all)])),
    }));
    for (const { text, sent } of queue.splice(0)) one.say(text, sent);
    sendNotice();
  }
  // The same conversation with other settings, or with a key
  const renew = async () => { completer.dispose(); sendNotice(); if (one) await begin(hasSaid && one.session ? one.session : undefined); };
  function over(why) {
    if (one) one.dispose();
    one = undefined;
    waiting(0);
    busy(false);
    tell("over", { text: why ? `The agent has ended: ${why}.` : "The conversation has ended.", acts: [["Start again", "again", "Enter does it, too"], ["Earlier conversations", "earlier"]] });
  }
  function busy(is) {
    if (is) hasSaid = true;
    else newShown.then(() => { for (const address of [...proposed.keys()]) hideChange(vscode.Uri.parse(address).query); }); // (a new file that could not be written)
    vscode.commands.executeCommand("setContext", "agent.isBusy", is);
    sendPlace();
  }
  function event(m, helper) {
    const { type, message = "", cwd } = m;
    names.hear(m, helper);
    if (/^session_(configured|updated)$/.test(type) && cwd) folder = cwd;
    if (/^(error|warning)$/.test(type) && message.includes("Set the Key for Claude")) sendNotice(message);
  }
  function waiting(count) {
    if (page) page.badge = { value: count, tooltip: count ? "The agent waits for your answer" : "" }; // (VS Code 1.89 takes 0 away, and not `undefined`)
  }
  async function asks(m) {
    waiting(1);
    if (m.type === "apply_patch_approval_request") showChange(m).catch(() => {}); // (the page shows the difference, too)
    if (page && page.visible) return;
    if (await vscode.window.showInformationMessage("The agent asks you something before it goes on.", "Show")) focus();
  }
  function answered(key, op, left) {
    waiting(left);
    const isNew = [...proposed.keys()].some((address) => vscode.Uri.parse(address).query === key && !fs.existsSync(vscode.Uri.parse(address).path));
    if (!isNew || !op || !/^approved/.test(op.decision)) hideChange(key); // (else `showNew` does it, when the file is there)
  }
  // A message to the agent, which the user has asked for with a command. `sent`: the same for an agent that does not know our
  // commands
  async function say(text, sent) {
    const wasBusy = one && one.isBusy;
    if (one) one.say(text, isOwn() ? sent : text);
    else queue.push({ text, sent: isOwn() ? sent : text });
    await focus();
    if (wasBusy) vscode.window.setStatusBarMessage("The agent does this when it is done with the last question", 5000);
  }
  function focus() {
    wantsKeys = !isHere || !pageSize; // (VS Code cannot give the keyboard to a page that is not there yet)
    return vscode.commands.executeCommand("agent.page.focus");
  }
  const promptOf = (name, rest) => `${tools.prompts.find((one) => one.name === name).text}${rest ? `\n\n${rest}` : ""}`;
  const run = (name, rest = "") => say(`/${name}${rest ? ` ${rest}` : ""}`, promptOf(name, rest));

  // ------------------------------------------------------------------------- the page

  function sendPlace() {
    const now = circuit.state();
    if (!now) return tell("place", { parts: ["No netlist is open"], title: "Open a netlist", acts: [] });
    const { deck, level, selected } = now, what = selected && (selected.part || selected.net);
    tell("place", {
      parts: [path.basename(deck), level.path || "top level", ...(what ? [what] : [])], title: "The agent sees this place. Click to show it",
      acts: one && one.isBusy ? [["Stop", "stop", "Stop the agent (Esc)", "stop"]] : [["Explain", "explain", `Explain ${what || level.path || "the netlist"} (Ctrl+F9)`], ["Checks", "checks", "Go through what may be a mistake in the netlist"]],
    });
  }
  const sendNotice = async (text) => {
    if (!text && (await hasKey())) return tell("notice", {});
    tell("notice", { text: text && !text.startsWith("There is no key") ? text.replace(/ Set another one .*/, "") : "The agent has no key for Claude yet.", acts: [["Set the key", "key", "Ask for an API key, and keep it on this computer"], ["Settings", "settings"]] });
  };
  const ACTS = {
    place: () => (circuit.state() ? showPlace() : vscode.commands.executeCommand("circuit.openNetlist")),
    explain: () => explain(), checks: () => run("checks"), stop: () => one && one.stop(),
    key: setKey, settings, again: () => begin(), earlier: () => begin(""),
  };
  function showPlace() {
    const { level, selected } = circuit.state();
    return circuit.show(level.path, selected && (selected.part ? { part: selected.part } : { net: selected.net }));
  }
  const TAKE = {
    here: () => (isHere = true),
    ready(m) {
      pageSize = m.size;
      if (wantsKeys) page.show(false);
      wantsKeys = false;
      sendPlace();
      sendNotice();
      if (!one) return begin();
      tell("out", { text: kept });
      one.resize(...pageSize);
    },
    size(m) {
      pageSize = m.size;
      if (one) one.resize(...pageSize);
    },
    input(m) {
      isTyping();
      if (one) one.type(m.text);
    },
    again: () => begin(),
    keys(m) {
      hasKeys = m.has;
      if (hasKeys) isTyping();
    },
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    paste: async () => tell("paste", { text: await vscode.env.clipboard.readText() }),
    web: (m) => /^https?:/.test(m.url) && vscode.env.openExternal(vscode.Uri.parse(m.url)),
    act: (m) => m.act in ACTS && ACTS[m.act](),
    names: async (m) => tell("names", { id: m.id, known: await namesIn(m.words, m.text) }),
    open: (m) => openName(m.word, m.text),
  };
  function resolveWebviewView(view) {
    const media = vscode.Uri.joinPath(context.extensionUri, "media");
    page = view;
    isHere = hasKeys = false;
    view.webview.options = { enableScripts: true, localResourceRoots: [media] };
    view.webview.onDidReceiveMessage((m) => Promise.resolve(view === page && m.type in TAKE && TAKE[m.type](m)).catch((e) => fail(e.message)));
    view.onDidDispose(() => view === page && (page = undefined, isHere = hasKeys = false));
    const load = () => {
      const nonce = crypto.randomBytes(16).toString("hex");
      view.webview.html = fs.readFileSync(vscode.Uri.joinPath(media, "page.html").fsPath, "utf8").replace(/{{media}}/g, String(view.webview.asWebviewUri(media))).replace(/{{source}}/g, view.webview.cspSource).replace(/{{nonce}}/g, nonce);
    };
    // (VS Code can lose a page on its way: the circuit plugin tells about it)
    const again = (patience) => setTimeout(() => { if (view !== page || isHere || patience > 100000) return; if (view.visible) load(); again(view.visible ? patience * 2 : patience); }, patience);
    load();
    again(10000);
  }

  // --------------------------------------------------------- names in the text of the agent

  function lineOf(word) {
    const [, name, line] = /^(.+?):(\d+)(?::\d+)?$/.exec(word) || [], now = circuit.state();
    if (!name) return undefined;
    const places = [path.resolve(folder || folderNow(), name.replace(/^~(?=\/)/, os.homedir())), ...(now ? [path.resolve(path.dirname(now.deck), name), ...now.files.filter((file) => file.endsWith(`/${name}`))] : [])], file = places.find((one) => fs.existsSync(one));
    return file && { file, line: +line };
  }
  async function namesIn(words, text) {
    const known = await names.known(words, text);
    return Object.fromEntries(words.flatMap((word) => (lineOf(word) ? [[word, "Show this line"]] : known[word] ? [[word, known[word].title]] : [])));
  }
  async function openName(word, text) {
    const line = lineOf(word);
    if (line) return keepKeys(() => circuit.showLine(line));
    const one = (await names.known([word], text))[word], why = one ? await keepKeys(() => circuit.show(one.at, one.what)) : `Nothing in the netlist that is open is called ${word}`;
    if (why) vscode.window.setStatusBarMessage(why, 6000);
  }

  // ---------------------------------------------------- a change that waits for an answer

  const proposed = new Map(); // the texts of the right side, by their addresses
  let newShown = Promise.resolve(); // the last new file is in the place of its text before
  const firstLine = (difference) => { const [, start] = /^@@ -\d+(?:,\d+)? \+(\d+)/m.exec(difference) || [0, 1], [, after = ""] = difference.split(/^@@.*@@.*\n/m); return Math.max(1, +start + Math.max(0, after.split("\n").findIndex((line) => /^[+-]/.test(line)))); };
  const editorOf = (file) => vscode.window.visibleTextEditors.find(({ document, viewColumn }) => viewColumn && document.uri.scheme === "file" && document.uri.fsPath === file);
  async function showChange({ call_id: id, changes }) {
    for (const [name, change] of Object.entries(changes)) {
      if (change.type === "delete") continue;
      const file = path.resolve(folder || folderNow(), name); // (an agent of the user's own can name it from its folder)
      const isNew = change.type === "add", document = documentOf(file), old = document ? document.getText() : isNew ? "" : await fs.promises.readFile(file, "utf8"), text = isNew ? change.content : changed(old, change.unified_diff);
      if (text === undefined) continue;
      const uri = vscode.Uri.from({ scheme: SCHEME, path: file, query: id }), line = isNew ? 1 : firstLine(change.unified_diff);
      proposed.set(String(uri), text);
      if (!isNew && !editorOf(file)) await circuit.showText({ file, line }); // (so the text is there when the change is made)
      const at = { viewColumn: isNew ? await circuit.columnOfText() : (editorOf(file) || {}).viewColumn, preserveFocus: true, preview: true, selection: new vscode.Range(line - 1, 0, line - 1, 0) };
      if (!proposed.has(String(uri))) return; // it was answered meanwhile
      if (isNew) await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri), at);
      else await vscode.commands.executeCommand("vscode.diff", vscode.Uri.file(file), uri, `${path.basename(file)}: what the agent wants to change`, at);
      if (!proposed.has(String(uri))) hideChange(id);
    }
  }
  const uriOf = ({ input }) => (input instanceof vscode.TabInputTextDiff ? input.modified : input instanceof vscode.TabInputText ? input.uri : undefined);
  function hideChange(id) {
    for (const address of [...proposed.keys()]) if (vscode.Uri.parse(address).query === id) proposed.delete(address);
    const tabs = vscode.window.tabGroups.all.flatMap((group) => group.tabs).filter((tab) => { const uri = uriOf(tab); return uri && uri.scheme === SCHEME && uri.query === id; });
    if (tabs.length) vscode.window.tabGroups.close(tabs, true).then(undefined, () => {});
  }
  // A file that the agent has written anew takes the place of its text before
  async function showNew(file) {
    const isIt = (tab) => { const uri = uriOf(tab); return uri && uri.scheme === SCHEME && uri.path === file; }, group = vscode.window.tabGroups.all.find((one) => one.tabs.some(isIt));
    if (!group) return;
    const tabs = group.tabs.filter(isIt);
    await vscode.window.showTextDocument(vscode.Uri.file(file), { viewColumn: group.viewColumn, preserveFocus: true, preview: true });
    for (const tab of tabs) hideChange(uriOf(tab).query);
  }

  // ------------------------------------------------------------------ what the user asks for

  // What a command is about: a row of the lists, a place in a text (its uri), or what is selected in the drawing. As a name that
  // the agent knows; "": nothing is meant
  async function subject(given) {
    if (given && (given.path !== undefined || given.first !== undefined) && !given.scheme) return given.path ?? (given.copies === 0 ? given.first : given.cell);
    const editor = vscode.window.activeTextEditor, isInText = given ? given.scheme : editor && NETLIST.language === editor.document.languageId;
    if (isInText && editor) {
      const { file, line, from, to } = cursor(), name = path.relative(folder || folderNow(), file), short = name.startsWith("..") ? file : name;
      if (from !== undefined && to > from) return `${short}:${from} to ${to}`;
      const found = isPart(file) && (await circuit.placeOf(editor.document, line - 1));
      if (!found) return `${short}:${line}`;
      if (found.what) return join(found.at, found.what.part);
      const { cell } = await circuit.ask("children", found.at);
      return cell || found.at;
    }
    const now = circuit.state();
    if (!now) return "";
    const { level, selected } = now;
    return selected ? (selected.part !== undefined ? join(level.path, selected.part) : selected.full || selected.net) : level.path;
  }
  async function explain(given) {
    const name = await subject(given);
    if (!name && !circuit.state()) return vscode.window.showInformationMessage("Open a netlist first: the agent explains what you select in it.", "Open a Netlist").then((isWanted) => isWanted && vscode.commands.executeCommand("circuit.openNetlist"));
    return run("explain", name || "the whole netlist");
  }
  async function writeHere() {
    const now = cursor();
    if (!now) return void inform("Put the cursor in the text of the netlist where something is missing.");
    const name = path.relative(folder || folderNow(), now.file), at = `${name.startsWith("..") ? now.file : name}:${now.line}`;
    const text = await vscode.window.showInputBox({ title: `What Is Missing at ${path.basename(now.file)}:${now.line}?`, prompt: "The agent writes it, and shows you the change first. Leave it empty if the text says it already.", placeHolder: "for example: a cascode for the mirror above, same sizes" });
    if (text !== undefined) return run("complete", `${at}${text.trim() ? ` ${text.trim()}` : ""}`);
  }
  async function testbench(given) {
    return run("testbench", await subject(given));
  }
  function settings() {
    return vscode.commands.executeCommand("workbench.action.openSettings", "@ext:netlist-db.circuit-agent");
  }
  // The same tools for an agent in a terminal
  async function connect() {
    const line = `claude mcp add circuit-workbench -- ${/^[\w./-]+$/.test(programs.agent) ? programs.agent : `'${programs.agent.replace(/'/g, "'\\''")}'`} mcp`;
    if (await vscode.window.showInformationMessage("Another agent can ask this window about the circuit, too: over MCP, the protocol for tools of agents. For Claude Code type this once in a terminal:", { modal: true, detail: line }, "Copy It")) vscode.env.clipboard.writeText(line);
  }

  // ---------------------------------------------------------------- completion at the cursor

  const completer = new Completer(() => [programs.agent, ["complete", writeSettings()], { env: completerEnvironment, stdio: ["pipe", "pipe", "pipe"] }]);
  let completerEnvironment, known, knownOf; // `known`: what the engine says, of the version `knownOf` of the netlist
  async function knownNow() {
    const now = circuit.state();
    if (!now) return undefined;
    if (knownOf !== now.version) {
      knownOf = now.version;
      const [ports, content, simulation] = await Promise.all([circuit.ask("ports"), circuit.ask("content", ""), circuit.ask("simulation")]);
      known = ports.error ? undefined : { ports, models: (content.rows || []).filter((row) => row.model), params: simulation.params || [] };
    }
    return known;
  }
  async function complete(document, position, { triggerKind }, token) {
    const isAsked = triggerKind === vscode.InlineCompletionTriggerKind.Invoke, when = setting("complete");
    if (when === "off" || (!isAsked && when !== "typing")) return undefined;
    if (isOwn()) return void (isAsked && vscode.window.setStatusBarMessage("Your own agent (agent.command) does not complete at the cursor. “Write Here with the Agent” asks it", 6000));
    if (!isAsked) {
      const { text } = document.lineAt(position.line);
      if (text.slice(position.character).trim() || /^\s*\*/.test(text) || !(await hasKey())) return undefined;
      await new Promise((done) => setTimeout(done, 600));
      if (token.isCancellationRequested) return undefined;
    }
    completerEnvironment = await agentEnvironment();
    const spot = spotOf(document.getText(), document.offsetAt(position), await knownNow());
    if (token.isCancellationRequested) return undefined;
    const answer = completer.ask(spot, (stop) => token.onCancellationRequested(stop));
    if (isAsked) vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: "$(sparkle) The agent completes the netlist" }, () => answer);
    const { text, error } = await answer;
    if (error && isAsked && !token.isCancellationRequested) refuse(error);
    else if (isAsked && !text && !token.isCancellationRequested) vscode.window.setStatusBarMessage("The agent has nothing for this place. “Write Here with the Agent” can ask you what is missing", 6000);
    return text ? [new vscode.InlineCompletionItem(text, new vscode.Range(position, position))] : undefined;
  }
  async function refuse(error) {
    if (!error.includes("Set the Key for Claude")) return void warn(`The netlist was not completed: ${error}`);
    if (await warn("The agent has no key for Claude that works, so it cannot complete the netlist.", "Set the Key")) setKey();
  }

  // A diagnostic of the netlist can be given to the agent, where the other corrections are
  const corrections = {
    provideCodeActions: (document, range, { diagnostics }) => diagnostics.slice(0, 3).map((one) => {
      const action = new vscode.CodeAction(`Ask the agent: ${one.message.split("\n")[0].slice(0, 80)}`, vscode.CodeActionKind.QuickFix);
      action.diagnostics = [one];
      action.command = { command: "agent.correct", title: action.title, arguments: [document.uri.fsPath, one.range.start.line + 1, one.message] };
      return action;
    }),
  };
  const correct = (file, line, message) => { const name = path.relative(folder || folderNow(), file), text = `Look at ${name.startsWith("..") ? file : name}:${line} and tell me what is wrong there and how to correct it: ${message}`; return say(text, text); };

  const commands = {
    open: focus, explain, checks: () => run("checks"), testbench, writeHere, complete: () => vscode.commands.executeCommand("editor.action.inlineSuggest.trigger"), correct,
    setKey, removeKey, settings, connect, stop: () => one && one.stop(),
    new: async () => { await focus(); if (one && hasSaid) await begin(); }, earlier: async () => { await focus(); await begin(""); },
  };
  context.subscriptions.push(
    ...Object.entries(commands).map(([name, act]) => vscode.commands.registerCommand(`agent.${name}`, act)),
    vscode.window.registerWebviewViewProvider("agent.page", { resolveWebviewView }, { webviewOptions: { retainContextWhenHidden: true } }),
    vscode.workspace.registerTextDocumentContentProvider(SCHEME, { provideTextDocumentContent: (uri) => proposed.get(String(uri)) }),
    vscode.languages.registerInlineCompletionItemProvider(NETLIST, { provideInlineCompletionItems: complete }),
    vscode.languages.registerCodeActionsProvider(NETLIST, corrections, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix] }),
    circuit.offer({ title: "Explain It with the Agent", key: "Ctrl+F9", run: () => explain() }),
    circuit.onDidMove(sendPlace),
    vscode.window.onDidChangeActiveTextEditor((editor) => editor && (lastText = editor)),
    vscode.workspace.onDidChangeConfiguration((e) => {
      if (["agent.baseUrl", "http.proxy"].some((name) => e.affectsConfiguration(name)) || (e.affectsConfiguration("agent") && !hasSaid)) return renew(); // (the way to Claude: without the new one the conversation could not go on)
      if (e.affectsConfiguration("agent")) { completer.dispose(); sendNotice(); }
    }));
  lastText = vscode.window.activeTextEditor;
}

module.exports = { activate };
