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

    // ---- a deck with the forms of a real one (test/workspace/real)
    const status = () => page.evaluate(() => document.querySelector("#status\\.editor\\.selection")?.textContent || "");
    const waitTab = (file) => page.waitForFunction((f) => document.querySelector(".tab.active")?.textContent.includes(f), file, { timeout: 15000 }).catch(() => {});
    const waitStatus = (re) => page.waitForFunction((r) => new RegExp(r).test(document.querySelector("#status\\.editor\\.selection")?.textContent || ""), re, { timeout: 10000 }).catch(() => {});
    const hoverText = async () => {
      await run("Show or Focus Hover");
      // (only a hover that is shown now: an old one stays in the page, hidden)
      await page.waitForSelector(".monaco-hover:not(.hidden) .monaco-hover-content", { state: "visible", timeout: 4000 }).catch(() => {});
      await sleep(1200);
      const text = await page.evaluate(() => {
        const shown = [...document.querySelectorAll(".monaco-hover-content")].find((e) => e.offsetParent !== null);
        return shown ? shown.innerText : "";
      });
      await page.keyboard.press("Escape");
      await sleep(300);
      return text.replace(/ /g, " ");
    };

    // 10. a node that has the name of a parameter is a net: F12 stays
    await open("real.sp");
    await goto(7, 7);
    await page.keyboard.press("F12");
    await sleep(2000);
    let where = `${await activeTab()} ${await status()}`;
    let hov = await hoverText();
    check("a node named like a parameter is not that parameter", /real\.sp Ln 7, Col 7/.test(where) && !/parameter/.test(hov), `${where} hover: ${hov.slice(0, 60) || "none"}`);

    // 11. the key of an X line is the parameter of the subckt
    await goto(8, 22);
    await page.keyboard.press("F12");
    await waitTab("stdcells.inc");
    await waitStatus("Ln 1, Col 25");
    where = `${await activeTab()} ${await status()}`;
    check("F12 on the key of an X line opens the subckt's parameter", /stdcells\.inc Ln 1, Col 25/.test(where), where);

    // 12. a model with bins: both cards, in a peek
    await open("real.sp");
    await goto(12, 16);
    await page.keyboard.press("F12");
    await page.waitForSelector(".peekview-widget", { timeout: 15000 }).catch(() => {});
    await sleep(1000);
    const peek = await page.evaluate(() => (document.querySelector(".peekview-widget")?.innerText || "").replace(/ /g, " "));
    check("F12 on a model with bins shows its cards", /pdk\.lib/.test(peek) && /nch\.1/.test(peek) && /nch\.2/.test(peek), peek.replace(/\s+/g, " ").slice(0, 140));
    await shot("9-bins-peek");
    await page.keyboard.press("Escape");

    // 13. the references of a net
    await goto(13, 5);
    await run("References: Find All References");
    await page.waitForFunction(() => /results? in/.test(document.querySelector(".sidebar")?.innerText || ""), null, { timeout: 15000 }).catch(() => {});
    const net = await page.evaluate(() => (document.querySelector(".sidebar")?.innerText || "").replace(/ /g, " "));
    check("Find All References on a node lists the places of its net", /6 results in 1 file/.test(net), net.replace(/\s+/g, " ").slice(0, 100));
    await shot("10-net-references");
    await run("View: Show Explorer");

    // 14. the hover over the key of a device gives the device, not a `.param`
    await goto(12, 19);
    hov = await hoverText();
    check("the hover over a device key gives the device's values", /m9 — mosfet, model nch/.test(hov) && /w = 5u/.test(hov) && !/^parameter/.test(hov), hov.replace(/\s+/g, " ").slice(0, 120));

    // 15. a statement that a `\` continues
    await open("joined.sp");
    await page.waitForSelector(".squiggly-error", { timeout: 20000 }).catch(() => {});
    await run("View: Focus Problems");
    await sleep(1000);
    const joinedProblems = await page.evaluate(() => (document.querySelector(".markers-panel")?.innerText || "").replace(/ /g, " "));
    const joinedText = await page.evaluate(() => [...document.querySelectorAll(".monaco-editor .view-lines .view-line")].map((l) => l.textContent.replace(/ /g, " ")).join("\n"));
    check("a `\\` continued line has its error and its value on its own line", /\[Ln 10, Col 2\]/.test(joinedProblems) && /^  'half\*1k'\s*= 900$/m.test(joinedText), `${joinedProblems.replace(/\s+/g, " ").slice(-60)} | ${(joinedText.match(/.*= 900.*/) || [""])[0]}`);
    await shot("11-joined");

    // 15b. what the evaluation of a deck finds: `x9` of real.sp calls a
    // subckt that nothing defines (the parser reads the line)
    const evaluated = joinedProblems.replace(/\s+/g, " ");
    const fault = (evaluated.match(/`x9`[^\[]*\[Ln \d+, Col \d+\]/) || [""])[0];
    check("the Problems panel has the fault that the evaluation of the deck finds", /calls subckt `nosuch`/.test(fault) && /unresolved_subckt/.test(fault) && /\[Ln 19, Col 1\]/.test(fault), fault.slice(0, 160) || evaluated.slice(0, 200));
    await run("View: Toggle Panel Visibility");
    await page.locator(".monaco-editor .view-lines").first().click();
    await goto(8, 4);
    await page.keyboard.press("F12");
    await waitStatus("Ln 3, Col 9");
    where = await status();
    check("F12 works on the line after a `\\`", /Ln 3, Col 9/.test(where), where);

    // 16. the Problems follow the typing
    await open("values.sp");
    const count = () => page.evaluate(() => document.querySelector("#status\\.problems")?.textContent.replace(/\s+/g, " ").trim());
    const before16 = await count();
    await goto(9, 1);
    await page.keyboard.press("Home");
    await page.keyboard.type("rbad a b 1k oops\n");
    await page.waitForFunction((b) => document.querySelector("#status\\.problems")?.textContent.replace(/\s+/g, " ").trim() !== b, before16, { timeout: 15000 }).catch(() => {});
    const during = await count();
    const marked = await page.evaluate(() => {
      const s = document.querySelector(".squiggly-error");
      return s ? Math.round(s.getBoundingClientRect().width) : 0;
    });
    await run("File: Revert File");
    await page.waitForFunction((b) => document.querySelector("#status\\.problems")?.textContent.replace(/\s+/g, " ").trim() === b, before16, { timeout: 15000 }).catch(() => {});
    const afterwards = await count();
    check("the Problems follow the typing, and mark one word", before16 !== during && afterwards === before16 && marked > 10 && marked < 60, `${before16} -> ${during} -> ${afterwards}, squiggle ${marked}px wide`);

    // 17. a large deck (E2E_BIG=<file>): the outline and a hover in time
    if (process.env.E2E_BIG) {
      const big = path.join(work, "big.sp");
      fs.copyFileSync(process.env.E2E_BIG, big);
      const t0 = Date.now();
      await open("big.sp");
      await page.keyboard.press(`${mod}+Shift+O`);
      await page.waitForFunction(() => document.querySelectorAll(".quick-input-list .monaco-list-row").length > 5, null, { timeout: 60000 }).catch(() => {});
      const outlineMs = Date.now() - t0;
      const rows = await page.locator(".quick-input-list .monaco-list-row").count();
      await page.keyboard.press("Escape");
      await goto(6, 1);
      const t1 = Date.now();
      hov = await hoverText();
      const hoverMs = Date.now() - t1;
      check("a large deck opens, with its outline and a hover", rows > 5 && /mosfet/.test(hov), `outline after ${outlineMs} ms, hover after ${hoverMs} ms (with the waits of the test)`);
      await shot("12-big");
    }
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
