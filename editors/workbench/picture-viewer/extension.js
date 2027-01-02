// Shows a picture in a tab, such as the plot that the agent has made of a simulation result. (The
// plugin of VS Code for that also plays sound and video, and is not in this program:
// cut/removed.txt)
const vscode = require("vscode");

// The picture fits into the tab. A click, or Space, shows it in its own size, and back
const pageOf = ({ cspSource }, picture) => `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src ${cspSource}; style-src 'unsafe-inline'">
<style>
  body { margin: 0; padding: 0; }
  label { display: grid; min-height: 100vh; place-items: center; }
  input { position: fixed; opacity: 0; }
  img { background: #fff; max-width: 100vw; max-height: 100vh; cursor: zoom-in; }
  input:checked + img { max-width: none; max-height: none; cursor: zoom-out; }
</style>
</head>
<body><label><input type="checkbox" autofocus aria-label="In its own size"><img src="${picture}" alt="This picture cannot be shown"></label></body>
</html>`;

function show({ uri }, { webview, onDidDispose }) {
  const folder = vscode.Uri.joinPath(uri, "..");
  let version = 0; // (the page would keep the picture that it has once loaded)
  webview.options = { localResourceRoots: [folder] };
  const load = () =>
    (webview.html = pageOf(
      webview,
      webview.asWebviewUri(uri).with({ query: `version=${++version}` }),
    ));
  const watcher = vscode.workspace.createFileSystemWatcher(new vscode.RelativePattern(folder, "*"));
  const again = (file) => file.path === uri.path && load();
  watcher.onDidChange(again);
  watcher.onDidCreate(again);
  onDidDispose(() => watcher.dispose());
  load();
}

exports.activate = ({ subscriptions }) =>
  subscriptions.push(
    vscode.window.registerCustomEditorProvider(
      "picture-viewer",
      { openCustomDocument: (uri) => ({ uri, dispose() {} }), resolveCustomEditor: show },
      { supportsMultipleEditorsPerDocument: true },
    ),
  );
