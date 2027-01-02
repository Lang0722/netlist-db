// Where the person is in the texts. VS Code also moves a cursor, or makes a text the active editor,
// because a program shows or writes something there. That does not count: the person has gone
// nowhere, and what they have selected in the drawing is still what they mean.
const vscode = require("vscode");

const LATER = 150; // ms until VS Code has told of all cursors that it has moved

function cursorOf({ context, now, view }) {
  const { Keyboard, Mouse, Command } = vscode.TextEditorSelectionChangeKind;
  const moved = new vscode.EventEmitter(); // the person has moved the cursor in this editor
  let text;
  // the text where the person has put the cursor, and the one where they were before they went to a
  // page
  let last;
  let leading = 0; // how many programs are at work in the texts now
  const goTo = (editor) => ([text, last] = [editor, editor || last]);
  const rest = () => setTimeout(() => leading--, LATER);

  // `act` shows, closes or writes something in the texts
  async function quietly(act) {
    leading++;
    try {
      return await view.keepKeys(act);
    } finally {
      rest();
    }
  }
  function moves({ textEditor: editor, kind }) {
    if (!leading || kind === Keyboard || kind === Mouse) {
      goTo(editor);
      return moved.fire(editor);
    }
    if (editor === text) text = undefined; // (the cursor is not where they have put it)
    // (else it only goes along with the text, which is another one now)
    if (editor === last && kind === Command) last = undefined;
  }
  // Another program has written the file, and VS Code has read it again: its cursors go along with
  // that
  function changed({ document }) {
    if (document.isDirty || !now.files.has(document.uri.fsPath)) return;
    leading++;
    // (a very large text keeps the plugins busy, and only after that they hear of the cursor)
    setTimeout(rest);
  }

  goTo(vscode.window.activeTextEditor);
  context.subscriptions.push(
    moved,
    vscode.window.onDidChangeActiveTextEditor((editor) => goTo(leading ? undefined : editor)),
    vscode.window.onDidChangeTextEditorSelection(moves),
    vscode.workspace.onDidChangeTextDocument(changed),
  );
  return {
    quietly,
    onDidMove: moved.event,
    get text() {
      return text;
    },
    get last() {
      return vscode.window.visibleTextEditors.find((one) => one === last);
    },
  };
}

module.exports = { cursorOf };
