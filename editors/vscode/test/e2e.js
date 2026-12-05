// End-to-end test of the extension in a real VS Code workbench: code-server
// (the VS Code workbench and extension host, served to a browser) with the
// packaged extension installed, driven through Chromium with Playwright.
// Each check does what a person does (open a file, press F12, read the
// hover) and reads what the workbench shows.
//
//   node test/e2e.js <code-server> <netlist-lsp> [<extension.vsix>]
//
// It works in a new temporary folder (profile, extensions, a copy of
// test/workspace) and removes it. E2E_SHOTS=<folder> keeps a screenshot of
// each step. The README says what it needs.
const { chromium } = require("playwright");
const cp = require("child_process");
const fs = require("fs");
const net = require("net");
const os = require("os");
const path = require("path");

const [codeServer, languageServer, vsixArg] = process.argv.slice(2);
if (!codeServer || !languageServer) {
  console.error("usage: node test/e2e.js <code-server> <netlist-lsp> [<extension.vsix>]");
  process.exit(2);
}
const root = path.resolve(__dirname, "..");
const vsix = path.resolve(vsixArg || path.join(root, `hspice-netlist-${require("../package.json").version}.vsix`));
const shots = process.env.E2E_SHOTS;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const results = [];
const check = (name, ok, detail) => {
  results.push({ name, ok, detail });
  console.log(`${ok ? "PASS" : "FAIL"}  ${name}${detail ? "  — " + detail : ""}`);
};

// The settings of the session: the server under test, no auto-save (one
// check is about a text that is not saved), and nothing that needs the
// network.
const SETTINGS = {
  "hspiceNetlist.server.path": path.resolve(languageServer),
  "files.autoSave": "off",
  "editor.inlayHints.enabled": "on",
  "editor.minimap.enabled": false,
  "workbench.startupEditor": "none",
  "workbench.secondarySideBar.defaultVisibility": "hidden",
  "workbench.colorTheme": "Default Light Modern",
  "security.workspace.trust.enabled": false,
  "telemetry.telemetryLevel": "off",
  "update.mode": "none",
  "extensions.autoUpdate": false,
  "chat.disableAIFeatures": true,
};

function freePort() {
  return new Promise((resolve) => {
    const server = net.createServer();
    server.listen(0, "127.0.0.1", () => {
      const { port } = server.address();
      server.close(() => resolve(port));
    });
  });
}

async function main() {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "hspice-e2e-"));
  const [dataDir, extDir, work] = ["data", "extensions", "work"].map((d) => path.join(temp, d));
  fs.mkdirSync(path.join(dataDir, "User"), { recursive: true });
  fs.writeFileSync(path.join(dataDir, "User", "settings.json"), JSON.stringify(SETTINGS, null, 1));
  fs.cpSync(path.join(__dirname, "workspace"), work, { recursive: true });
  if (shots) fs.mkdirSync(shots, { recursive: true });
  const profile = ["--user-data-dir", dataDir, "--extensions-dir", extDir];
  cp.execFileSync(codeServer, [...profile, "--install-extension", vsix], { stdio: "ignore" });
  const PORT = await freePort();
  const server = cp.spawn(codeServer, ["--auth", "none", "--bind-addr", `127.0.0.1:${PORT}`, ...profile,
    "--disable-telemetry", "--disable-update-check", "--disable-workspace-trust", work],
    { stdio: ["ignore", "pipe", "pipe"] });
  let log = "";
  server.stdout.on("data", (d) => (log += d));
  server.stderr.on("data", (d) => (log += d));
  for (let k = 0; k < 100 && !log.includes("HTTP server listening"); k++) await sleep(200);
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1500, height: 950 }, deviceScaleFactor: 2 });
  const shot = async (name) => {
    if (shots) await page.screenshot({ path: path.join(shots, name + ".png") });
  };
  try {
    await page.goto(`http://127.0.0.1:${PORT}/?folder=${encodeURIComponent(work)}`);
    await page.waitForSelector(".monaco-workbench", { timeout: 60000 });
    await sleep(3000);
    const mod = "Control";
    const open = async (file) => {
      await page.keyboard.press(`${mod}+P`);
      await page.waitForSelector(".quick-input-widget:not([style*='display: none']) input");
      await page.keyboard.type(file, { delay: 20 });
      await sleep(800);
      await page.keyboard.press("Enter");
      await page.waitForFunction((f) => document.querySelector(".tab.active")?.textContent.includes(f), file, { timeout: 15000 });
      await sleep(1200);
    };
    const goto = async (line, col) => {
      await page.keyboard.press(`${mod}+G`);
      await page.waitForSelector(".quick-input-widget:not([style*='display: none']) input");
      await page.keyboard.type(`${line}:${col}`, { delay: 20 });
      await page.keyboard.press("Enter");
      await sleep(400);
    };
    const activeTab = () => page.evaluate(() => document.querySelector(".tab.active .label-name")?.textContent);
    const run = async (command) => {
      await page.keyboard.press("F1");
      await page.waitForSelector(".quick-input-widget:not([style*='display: none']) input");
      await page.keyboard.type(command, { delay: 15 });
      await sleep(700);
      await page.keyboard.press("Enter");
      await sleep(900);
    };

    // 1. the language and the server
    await open("top.sp");
    const mode = await page.evaluate(() => document.querySelector("#status\\.editor\\.mode")?.textContent);
    check("the file is the language HSPICE", /HSPICE/.test(mode || ""), mode);

    // 2. diagnostics: `r9 a` on line 12
    await page.waitForSelector(".squiggly-error", { timeout: 20000 }).catch(() => {});
    const squiggles = await page.locator(".squiggly-error").count();
    await run("View: Focus Problems");
    await sleep(800);
    const problems = await page.evaluate(() => document.querySelector(".markers-panel")?.innerText || "");
    check("the Problems panel has the parser's error", squiggles > 0 && /Syntax error|\[Ln 12/.test(problems), problems.replace(/\s+/g, " ").slice(0, 120));
    await shot("1-diagnostics");
    await run("View: Toggle Panel Visibility");

    // 3. the outline (Go to Symbol in Editor)
    await page.locator(".monaco-editor .view-lines").first().click();
    await page.keyboard.press(`${mod}+Shift+O`);
    await sleep(1500);
    const symbols = await page.evaluate(() => [...document.querySelectorAll(".quick-input-list .monaco-list-row .label-name")].map((e) => e.textContent.trim()));
    check("the outline lists the subckt and the elements", ["local", "x1", "m1", "half"].every((s) => symbols.includes(s)), symbols.join(" "));
    await shot("2-outline");
    await page.keyboard.press("Escape");

    // 4. go to definition: `inv` of `x1 in out vdd 0 inv wn=2u`
    await goto(5, 18);
    await page.keyboard.press("F12");
    await page.waitForFunction(() => document.querySelector(".tab.active")?.textContent.includes("cells.inc"), null, { timeout: 15000 }).catch(() => {});
    await page.waitForFunction(() => /Ln 1, Col 9/.test(document.querySelector("#status\\.editor\\.selection")?.textContent || ""), null, { timeout: 10000 }).catch(() => {});
    const tab = await activeTab();
    const cursor = await page.evaluate(() => document.querySelector("#status\\.editor\\.selection")?.textContent);
    check("F12 on the subckt of an X line opens its definition", tab === "cells.inc" && /Ln 1, Col 9/.test(cursor || ""), `${tab} ${cursor}`);
    await shot("3-definition");

    // 5. find references of `inv`, from its definition
    await run("References: Find All References");
    await page.waitForFunction(() => /top\.sp/.test(document.querySelector(".sidebar")?.innerText || ""), null, { timeout: 15000 }).catch(() => {});
    const refs = await page.evaluate(() => (document.querySelector(".sidebar")?.innerText || "").replace(/\u00a0/g, " "));
    check("Find All References finds the X line that calls the subckt", /2 results in 2 files/.test(refs) && /cells\.inc/.test(refs) && /top\.sp/.test(refs), refs.replace(/\s+/g, " ").slice(0, 160));
    await shot("4-references");
    await run("View: Show Explorer");

    // 6. hover with values: `wn` in `mn y a vss vss nch w=wn`, evaluated in top.sp
    await open("top.sp");
    await open("cells.inc");
    await goto(2, 23);
    await run("Show or Focus Hover");
    await page.waitForSelector(".monaco-hover-content", { timeout: 15000 }).catch(() => {});
    await sleep(1500);
    let hover = await page.evaluate(() => document.querySelector(".monaco-hover-content")?.innerText || "");
    check("the hover gives the value of a parameter in its instance", /in x1: 2u \(2e-6\)/.test(hover) && /Evaluated in the deck top\.sp/.test(hover), hover.replace(/\s+/g, " ").slice(0, 200));
    await shot("5-hover-values");
    await page.keyboard.press("Escape");

    // 7. values in the text, and per-instance values of a subckt with two instances
    await open("values.sp");
    await page.waitForFunction(() => document.querySelector(".monaco-editor .view-lines")?.textContent.includes("= 900m"), null, { timeout: 20000 }).catch(() => {});
    const text = await page.evaluate(() => [...document.querySelectorAll(".monaco-editor .view-lines .view-line")].map((l) => l.textContent.replace(/ /g, " ")).join("\n"));
    check("values are shown in the text", /half='vdd_v\/2'\s*= 900m/.test(text) && /'half\*1k'\s*= 900/.test(text) && /'g\*10'\s*= 20/.test(text) && !/'wn\*2'\s*=/.test(text), (text.match(/.*= \d.*/g) || []).join(" | "));
    await goto(4, 21);
    await run("Show or Focus Hover");
    await page.waitForSelector(".monaco-hover-content", { timeout: 15000 }).catch(() => {});
    await sleep(1500);
    hover = await page.evaluate(() => document.querySelector(".monaco-hover-content")?.innerText || "");
    check("the hover gives one value for each instance", /in x1: 2u/.test(hover) && /in x2: 1u/.test(hover), hover.replace(/\s+/g, " ").slice(0, 200));
    await shot("6-inlay-and-hover");
    await page.keyboard.press("Escape");

    // 8. folding
    const before = await page.locator(".monaco-editor .view-lines .view-line").count();
    const markers = await page.locator(".monaco-editor .cldr.codicon-folding-expanded").count();
    await run("Fold All");
    await sleep(800);
    const after = await page.locator(".monaco-editor .view-lines .view-line").count();
    check("the subckts fold", markers >= 3 && after < before, `${markers} fold markers, ${before} -> ${after} lines`);
    await shot("7-folded");
    await run("Unfold All");

    // 9. an edit that is not saved is evaluated
    await goto(2, 14);
    for (let k = 0; k < 3; k++) await page.keyboard.press("Shift+ArrowRight");
    await page.keyboard.type("3.3");
    await page.waitForFunction(() => document.querySelector(".monaco-editor .view-lines")?.textContent.includes("= 1.65"), null, { timeout: 20000 }).catch(() => {});
    const edited = await page.evaluate(() => document.querySelector(".monaco-editor .view-lines")?.textContent.replace(/ /g, " "));
    const dirty = await page.evaluate(() => !!document.querySelector(".tab.active.dirty"));
    check("an edit that is not saved changes the values", dirty && /vdd_v=3\.3/.test(edited) && /= 1\.65\b/.test(edited) && /= 1\.65k/.test(edited), (edited.match(/= 1\.65k?/g) || []).join(" "));
    await shot("8-unsaved-edit");
    // (leave the file as it was: the editor keeps an unsaved text for the next session)
    await run("File: Revert File");
  } catch (e) {
    check("the session ran to its end", false, String(e).slice(0, 300));
    await shot("error").catch(() => {});
  } finally {
    await browser.close();
    server.kill();
    fs.rmSync(temp, { recursive: true, force: true });
  }
  const failed = results.filter((r) => !r.ok).length;
  console.log(`${results.length - failed} of ${results.length} passed`);
  process.exit(failed ? 1 : 0);
}
main();
