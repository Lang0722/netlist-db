// The small plugin that shows a plot of the agent in a tab (../../picture-viewer), in a window
// without a screen (circuit/test/window.js)
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { windowOf, until, Uri } = require("../../circuit/test/window");

test("a picture in a tab: the page has it, and has it anew when its file is written again", async (t) => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), "picture-"));
  const file = path.join(folder, 'v(out) "1".png');
  const w = windowOf(t, { folder });
  const pause = () => new Promise((done) => setTimeout(done, 100));
  t.after(() => fs.rmSync(folder, { recursive: true, force: true }));
  fs.writeFileSync(file, "one");
  await w.start("picture-viewer");
  await w.run("vscode.open", Uri.file(file));
  const [tab] = w.window.tabGroups.all[0].tabs;
  const { page } = tab;
  const version = () => {
    const [, at, number] = /<img src="([^"?]*)\?version%3D(\d+)" /.exec(page.html);
    assert.equal(decodeURIComponent(at), `file://${file}`);
    return +number;
  };
  assert.deepEqual(
    [
      version(),
      page.webview.options.localResourceRoots.map(String),
      page.webview.options.enableScripts,
    ],
    [1, [String(Uri.file(folder))], undefined],
  );
  // another file beside it is no reason
  fs.writeFileSync(path.join(folder, "other.png"), "other");
  await pause();
  assert.equal(version(), 1);
  // written again, and as a new file in its place
  fs.writeFileSync(file, "two");
  await until(() => version() > 1, "the new picture");
  await pause();
  const now = version();
  fs.renameSync(path.join(folder, "other.png"), file);
  await until(() => version() > now, "the picture in its place");
  // nobody follows it when the tab is closed
  await w.window.tabGroups.close(tab);
  await pause();
  const { loads } = page;
  fs.writeFileSync(file, "three");
  await pause();
  assert.equal(page.loads, loads);
});
