// An agent beside the circuit: it explains the netlist that is open, and writes in it. This file joins its page (chat.js, or
// terminal.js), its programs (talk.js, harness/), and the circuit plugin, whose questions it can ask (tools.js).
const vscode = require("vscode");
const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { answerAt, clean, ownName, privateFolder } = require("./lines");
const { chatOf } = require("./chat");
const { citesOf } = require("./cite");
const { Completer, spotOf } = require("./complete");
const { namesOf } = require("./names");
const { terminalOf } = require("./terminal");
const { textsOf } = require("./texts");
const { newsOf, toolsOf } = require("./tools");

const KEY = "anthropicKey", NETLIST = { language: "spice" };
const join = (above, name) => (above ? `${above}.${name}` : name);
// A box shows one line of its text only, unless it has a button. So a longer text gets one: all of it can be read
const box = (kind) => (text, ...buttons) => vscode.window[kind](text, ...(buttons.length || text.length < 55 ? buttons : ["OK"]));
const [inform, warn, fail] = ["showInformationMessage", "showWarningMessage", "showErrorMessage"].map(box);

async function activate(context) {
  const circuit = vscode.extensions.getExtension("netlist-db.circuit").exports;
  const setting = (name) => vscode.workspace.getConfiguration("agent").get(name);
  const programs = { agent: context.asAbsolutePath("bin/circuit-agent"), page: context.asAbsolutePath("bin/agenttui") };
  const folderOfAll = privateFolder(), base = path.join(folderOfAll, ownName()), files = { tools: `${base}.tools.sock`, settings: `${base}.settings.json` };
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

  const tools = toolsOf(circuit, () => folder || folderNow()), names = namesOf(circuit, tools), cites = citesOf(circuit, tools);
  const fullOf = (name) => path.resolve(folder || folderNow(), name); // (an agent of the user's own can name a file from its folder)
  async function textOf(file) { const document = documentOf(file); return document ? document.getText() : fs.promises.readFile(file, "utf8"); }
  const texts = textsOf({ circuit, fullOf, textOf });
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
    texts.written(file);
    if (face.written) face.written();
    if (!isPart(file)) return "The netlist that is open does not use this file.";
    const why = await circuit.read();
    if (why) return `The netlist cannot be read now: ${why}`;
    const now = await circuit.ask("checks");
    return was && !was.error && !now.error ? newsOf(was, now) : "";
  }
  // A file that is open is changed in the editor: so the user can undo it, and keeps edits that are not saved. The answer is what
  // is not as it should be, `{ note }`; undefined: the file is not open
  async function edit(file, text) {
    const document = documentOf(file);
    if (!document) return undefined;
    const old = document.getText(), wasDirty = document.isDirty, most = Math.min(old.length, text.length);
    let [start, end] = [0, 0]; // only what is different, or the cursor would go to the end
    while (start < most && old[start] === text[start]) start++;
    while (end < most - start && old[old.length - 1 - end] === text[text.length - 1 - end]) end++;
    const edit = new vscode.WorkspaceEdit();
    edit.replace(document.uri, new vscode.Range(document.positionAt(start), document.positionAt(old.length - end)), text.slice(start, text.length - end));
    if (!(await vscode.workspace.applyEdit(edit))) throw new Error("the editor did not take the change");
    if (wasDirty) return { note: "The person has changes in this file that are not saved, so it was not saved now either. The circuit tools see it as it was, until the person saves it." };
    return (await document.save()) ? {} : { note: "The change is in the editor, but the file could not be saved." };
  }
  async function write({ path: file, text }) {
    if (face.seen) await face.seen(file);
    before.set(file, await checks(file));
    const one = await edit(file, text);
    return one ? { done: true, note: one.note || (await news(file)) } : { done: false };
  }
  // The same for the person, who takes a change of the agent back
  async function put(file, text) {
    if (!(await edit(file, text))) await fs.promises.writeFile(file, text);
    if (isPart(file)) await circuit.read();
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
    const set = {
      model: setting("model").trim() || undefined, effort: setting("effort"), baseUrl: setting("baseUrl").trim() || undefined, commands: setting("commands"),
      approval: setting("approval"), trusted: vscode.workspace.isTrusted, mcpServers: setting("servers"), cwd: folder || folderNow(), workbench: files.tools,
    };
    fs.writeFileSync(files.settings, JSON.stringify(set), { mode: 0o600 });
    return files.settings;
  }

  // ------------------------------------------------------------------ the conversation

  let page, load, isHere = false, hasKeys = false, wantsKeys = false; // the view, what loads its page, the page is there, it has the keyboard, or gets it then
  let one, hasSaid = false, beginning = 0; // the conversation, something was said in it
  let goesOn, isComing = false; // the saved conversation that comes first, and one is on its way
  const queue = []; // messages for it, until it is there
  const tell = (type, more) => page && isHere && page.webview.postMessage({ type, ...more });

  // `earlier`: this saved conversation comes first. (In the terminal "" is the list of them)
  async function begin(earlier = goesOn) {
    const mine = ++beginning;
    if (one) one.dispose();
    one = undefined;
    goesOn = earlier;
    hasSaid = false;
    isComing = true;
    waiting(0);
    face.clear();
    await isServed;
    const env = await agentEnvironment();
    if (mine !== beginning || !face.isReady()) return;
    folder = folderNow();
    const missing = isOwn() ? undefined : Object.values(programs).find((file) => !fs.existsSync(file));
    if (missing) return over(`${missing} is not there: this plugin was built without its programs (see editors/workbench/build.sh)`);
    const own = (one = face.start({
      cwd: folder, earlier, env, command: ownCommand() || [programs.agent, "serve", writeSettings()],
      tell: Object.fromEntries(Object.entries({ asks, answered, busy, event, over, given: face.given, waits: face.waits || (() => {}) }).map(([name, act]) => [name, (...all) => own === one && act(...all)])),
    }));
    goesOn = undefined;
    isComing = false;
    for (const all of queue.splice(0)) one.say(...all);
    sendNotice();
  }
  const anew = () => { goesOn = undefined; return begin(); };
  // What the next one goes on with: the conversation, and the messages that wait for the end of a turn
  function kept() {
    if (!one) return goesOn;
    queue.push(...one.waiting);
    return hasSaid && one.session ? one.session : undefined;
  }
  // The same conversation with other settings, or with a key
  const renew = async () => { completer.dispose(); sendNotice(); if (one) await begin(kept()); };
  let isDue = false; // that waits until the agent has done what it was told
  function renewWhenDone() {
    isDue = Boolean(one && (one.isBusy || one.waiting.length));
    if (!isDue) renew();
  }
  function over(why) {
    if (one) one.dispose();
    one = goesOn = undefined;
    isComing = false;
    waiting(0);
    busy(false);
    const more = { text: why ? `The agent has ended: ${why}.` : "The conversation has ended.", acts: [["Start again", "again", "Enter does it, too"], ["Earlier conversations", "earlier"]] };
    if (face.over) face.over(more);
    else tell("over", more);
  }
  function busy(is) {
    if (is) hasSaid = true;
    else texts.end();
    if (face.busy) face.busy(is);
    vscode.commands.executeCommand("setContext", "agent.isBusy", is);
    sendPlace();
    if (!is && isDue) queueMicrotask(renewWhenDone); // (the page gets the last event of the turn first)
  }
  function event(m, helper) {
    const { type, message = "", cwd } = m;
    names.hear(m, helper);
    if (/^session_(configured|updated)$/.test(type) && cwd) folder = cwd;
    if (type === "session_configured" && (m.initial_messages || []).length) hasSaid = true; // (it is a saved one)
    if (/^(error|warning)$/.test(type) && message.includes("Set the Key for Claude")) sendNotice(message);
    if (face.event) face.event(m, helper);
  }
  function waiting(count) {
    if (page) page.badge = { value: count, tooltip: count ? "The agent waits for your answer" : "" }; // (VS Code 1.89 takes 0 away, and not `undefined`)
  }
  async function asks(m, helper) {
    waiting(1);
    face.asks(m, helper);
    if (page && page.visible) return;
    if (await vscode.window.showInformationMessage("The agent asks you something before it goes on.", "Show")) focus();
  }
  function answered(key, op, left) {
    waiting(left);
    if (face.answered) face.answered(key, op);
    else texts.answered(key, Boolean(op && /^approved/.test(op.decision)));
  }
  // A message to the agent. `joins`: it does not wait for the end of a turn
  function speak(shown, sent = shown, joins = false) {
    if (one) return one.say(shown, sent, joins);
    queue.push([shown, sent]);
    if (page && isHere && !isComing) begin(); // (else the page does it)
  }
  // One that the user has asked for with a command. `sent`: the same for an agent that does not know our commands; `name`: what
  // it is about
  async function say(text, sent, name) {
    const wasBusy = one && one.isBusy, cite = face === faces.chat && name ? await cites.named(name) : undefined, note = cite ? cites.noteOf([cite]) : "";
    speak(text + note, (isOwn() ? sent : text) + note);
    await focus();
    if (wasBusy && face === faces.terminal) vscode.window.setStatusBarMessage("The agent does this when it is done with the last question", 5000);
  }
  function focus() {
    wantsKeys = !isHere || !face.isReady(); // (VS Code cannot give the keyboard to a page that is not there yet)
    return vscode.commands.executeCommand("agent.page.focus");
  }
  const promptOf = (name, rest) => `${tools.prompts.find((one) => one.name === name).text}${rest ? `\n\n${rest}` : ""}`;
  // `about`: the name in `rest` that it is about
  const run = (name, rest = "", about = rest) => say(`/${name}${rest ? ` ${rest}` : ""}`, promptOf(name, rest), about);

  // ------------------------------------------------------------------------- the page

  const sendPlace = () => page && face.place(Boolean(one && one.isBusy)); // (the chat has the checks counted: that takes seconds in a very large netlist)
  const sendNotice = async (text) => {
    if (!text && (await hasKey())) return tell("notice", {});
    tell("notice", { text: text && !text.startsWith("There is no key") ? text.replace(/ Set another one .*/, "") : "The agent has no key for Claude yet.", acts: [["Set the key", "key", "Ask for an API key, and keep it on this computer"], ["Settings", "settings"]] });
  };
  const openNetlist = () => vscode.commands.executeCommand("circuit.openNetlist");
  const ACTS = {
    place: () => (circuit.state() ? showPlace() : openNetlist()), openNetlist, example: () => vscode.commands.executeCommand("circuit.example"),
    explain: () => explain(), checks: () => run("checks"), testbench: () => testbench(), stop: () => one && one.stop(),
    key: setKey, settings, again: anew, earlier: () => face.earlier(),
  };
  const act = (name) => name in ACTS && ACTS[name]();
  function showPlace() {
    const { level, selected } = circuit.state();
    return circuit.show(level.path, selected && (selected.part ? { part: selected.part } : { net: selected.net }));
  }
  // Both pages. Each has what it needs of the plugin, and the messages of its page (`take`)
  const parts = {
    circuit, tools, cites, texts, programs, base, environment, tell, fullOf, textOf, put, begin, anew, speak, run, act, isTyping, version: vscode.version,
    namesIn, leadsTo, openName, conversation: () => one, readClipboard: () => vscode.env.clipboard.readText(),
    pageIsReady() {
      if (wantsKeys) page.show(false);
      wantsKeys = false;
      sendPlace();
      sendNotice();
    },
  };
  const faces = { chat: chatOf(parts), terminal: terminalOf(parts) }, wantedFace = () => (setting("page") === "terminal" ? faces.terminal : faces.chat);
  let face = wantedFace();
  const TAKE = {
    here: () => (isHere = true),
    again: () => anew(),
    keys(m) {
      hasKeys = m.has;
      if (hasKeys) isTyping();
    },
    copy: (m) => vscode.env.clipboard.writeText(m.text),
    web: (m) => /^https?:/.test(m.url) && vscode.env.openExternal(vscode.Uri.parse(m.url)),
    act: (m) => act(m.act),
    names: async (m) => tell("names", { id: m.id, known: await namesIn(m.words, m.text) }),
    open: (m) => openName(m),
  };
  // The other page, with the same conversation
  function turn() {
    if (wantedFace() === face) return;
    const session = kept();
    if (one) one.dispose();
    one = undefined;
    beginning++;
    face.clear();
    face = wantedFace();
    goesOn = session;
    if (page) load();
  }
  function resolveWebviewView(view) {
    const media = vscode.Uri.joinPath(context.extensionUri, "media"), shared = vscode.Uri.joinPath(vscode.extensions.getExtension("netlist-db.circuit").extensionUri, "media");
    page = view;
    view.webview.options = { enableScripts: true, localResourceRoots: [media, shared] };
    view.webview.onDidReceiveMessage(async ({ type, ...m }) => {
      const take = view === page && (isHere || type === "here") && (face.take[type] || TAKE[type]); // (the page before can still say something)
      if (take) await Promise.resolve(take(m)).catch((e) => fail(e.message));
    });
    const gone = () => { isHere = hasKeys = false; if (face.left) face.left(); };
    view.onDidDispose(() => view === page && (page = undefined, gone()));
    load = () => {
      const nonce = crypto.randomBytes(16).toString("hex"), given = { media: view.webview.asWebviewUri(media), circuit: view.webview.asWebviewUri(shared), source: view.webview.cspSource, nonce };
      gone();
      view.webview.html = fs.readFileSync(vscode.Uri.joinPath(media, face.file).fsPath, "utf8").replace(/{{(\w+)}}/g, (all, name) => String(given[name]));
    };
    // (VS Code can lose a page on its way: the circuit plugin tells about it)
    const again = (patience) => setTimeout(() => { if (view !== page || isHere || patience > 100000) return; if (view.visible) load(); again(view.visible ? patience * 2 : patience); }, patience);
    load();
    again(10000);
  }

  // --------------------------------------------------------- names in the text of the agent

  function lineOf(word) {
    const [, name, line] = /^(.+?):(\d+)(?::\d+| to \d+)?$/.exec(word) || [], now = circuit.state();
    if (!name) return undefined;
    const places = [fullOf(name.replace(/^~(?=\/)/, os.homedir())), ...(now ? [path.resolve(path.dirname(now.deck), name), ...now.files.filter((file) => file.endsWith(`/${name}`))] : [])], file = places.find((one) => fs.existsSync(one));
    return file && { file, line: +line };
  }
  async function namesIn(words, text, isName) {
    const known = await names.known(words, text, isName);
    return Object.fromEntries(words.flatMap((word) => (lineOf(word) ? [[word, "Show this line"]] : known[word] ? [[word, known[word].title]] : [])));
  }
  // Where something on the page leads: `{ file, line }` or `{ at, what }`. It is a `word` in a line of the agent (that it has
  // written as a name, `isName`), the `full` name of what a message cites, or the place itself
  async function leadsTo({ word, text, isName, full, at, what }) {
    return at !== undefined ? { at, what } : lineOf(full || word) || (full ? cites.placeOf(full) : (await names.known([word], text, isName))[word]);
  }
  async function openName(m) {
    const to = await leadsTo(m), why = !to ? `Nothing in the netlist that is open is called ${m.full || m.word}` : await keepKeys(() => (to.file ? circuit.showLine(to) : circuit.show(to.at, to.what)));
    if (why) vscode.window.setStatusBarMessage(why, 6000);
  }

  // ------------------------------------------------------------------ what the user asks for

  const shortName = (file) => { const name = path.relative(folder || folderNow(), file); return name.startsWith("..") ? file : name; }; // (as the agent finds it)
  // What a command is about: a row of the lists, a place in a text (its uri), or what is selected in the drawing. As a name that
  // the agent knows; "": nothing is meant
  async function subject(given) {
    if (given && (given.path !== undefined || given.first !== undefined) && !given.scheme) return given.path ?? (given.copies === 0 ? given.first : given.cell);
    const editor = vscode.window.activeTextEditor, isInText = given ? given.scheme : editor && NETLIST.language === editor.document.languageId;
    if (isInText && editor) {
      const { file, line, from, to } = cursor(), short = shortName(file);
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
    if (!name && !circuit.state()) return vscode.window.showInformationMessage("Open a netlist first: the agent explains what you select in it.", "Open a Netlist").then((isWanted) => isWanted && openNetlist());
    return run("explain", name || (face === faces.chat ? path.basename(circuit.state().deck) : "the whole netlist"));
  }
  // Puts what is meant into the box of the chat, for a question about it
  async function cite(given) {
    const one = await cites.named(await subject(given));
    await focus();
    if (one) face.cite(one);
  }
  async function writeHere() {
    const now = cursor();
    if (!now) return void inform("Put the cursor in the text of the netlist where something is missing.");
    const at = `${shortName(now.file)}:${now.line}`;
    const text = await vscode.window.showInputBox({ title: `What Is Missing at ${path.basename(now.file)}:${now.line}?`, prompt: "The agent writes it, and shows you the change first. Leave it empty if the text says it already.", placeHolder: "for example: a cascode for the mirror above, same sizes" });
    if (text !== undefined) return run("complete", `${at}${text.trim() ? ` ${text.trim()}` : ""}`, at);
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
  let completerEnvironment, known, knownOf; // `known`: what the engine says, or will say, of the version `knownOf` of the netlist
  function knownNow() {
    const now = circuit.state();
    if (now && knownOf !== now.version) [knownOf, known] = [now.version, factsOf()];
    return now && known;
  }
  async function factsOf() {
    const [ports, content, simulation] = await Promise.all([circuit.ask("ports"), circuit.ask("content", ""), circuit.ask("simulation")]);
    return ports.error ? undefined : { ports, models: (content.rows || []).filter((row) => row.model), params: simulation.params || [] };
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
  const correct = (file, line, message) => { const at = `${shortName(file)}:${line}`, text = `Look at ${at} and tell me what is wrong there and how to correct it: ${message}`; return say(text, text, at); };

  const commands = {
    open: focus, explain, ask: cite, checks: () => run("checks"), testbench, writeHere, complete: () => vscode.commands.executeCommand("editor.action.inlineSuggest.trigger"), correct,
    setKey, removeKey, settings, connect, stop: () => one && one.stop(),
    new: async () => { await focus(); if (!one || hasSaid) await anew(); }, earlier: async () => { await focus(); await face.earlier(); },
    ...Object.fromEntries([["chooseModel", "model"], ["chooseApproval", "approvals"]].map(([command, name]) => [command, async () => { await focus(); if (face.ask) await face.ask({ type: "slash_command", name }); }])),
  };
  context.subscriptions.push(
    ...Object.entries(commands).map(([name, act]) => vscode.commands.registerCommand(`agent.${name}`, act)),
    vscode.window.registerWebviewViewProvider("agent.page", { resolveWebviewView }, { webviewOptions: { retainContextWhenHidden: true } }),
    texts.provider,
    vscode.languages.registerInlineCompletionItemProvider(NETLIST, { provideInlineCompletionItems: complete }),
    vscode.languages.registerCodeActionsProvider(NETLIST, corrections, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix] }),
    circuit.offer({ title: "Ask the Agent About It …", key: "Ctrl+I", run: () => cite() }), circuit.offer({ title: "Explain It with the Agent", key: "Ctrl+F9", run: () => explain() }),
    circuit.onDidMove(sendPlace),
    vscode.window.onDidChangeActiveTextEditor((editor) => editor && (lastText = editor)),
    vscode.workspace.onDidGrantWorkspaceTrust(renewWhenDone),
    vscode.workspace.onDidChangeConfiguration((e) => {
      if (e.affectsConfiguration("agent.page")) return turn();
      if (["agent.baseUrl", "http.proxy"].some((name) => e.affectsConfiguration(name)) || (e.affectsConfiguration("agent") && !hasSaid)) return renew(); // (the way to Claude: without the new one the conversation could not go on)
      if (e.affectsConfiguration("agent")) { completer.dispose(); sendNotice(); }
    }));
  lastText = vscode.window.activeTextEditor;
}

module.exports = { activate };
