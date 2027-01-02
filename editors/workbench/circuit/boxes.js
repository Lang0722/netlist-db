// The boxes with a message for the person. One shows a single line of its text only, unless it has
// a button. So a longer text gets one: all of it can be read.
const vscode = require("vscode");

const box =
  (kind) =>
  (text, ...buttons) =>
    vscode.window[kind](text, ...(buttons.length || text.length < 55 ? buttons : ["OK"]));
const [inform, warn, fail] = [
  "showInformationMessage",
  "showWarningMessage",
  "showErrorMessage",
].map(box);
// What Virtuoso says of an error goes to somebody who can do something about it
const tellError = (text) =>
  void warn(text, "Copy This Text").then(
    (isWanted) => isWanted && vscode.env.clipboard.writeText(text),
  );
const isYes = async (question, detail, words) =>
  (await vscode.window.showInformationMessage(question, { modal: true, detail }, words)) === words;

module.exports = { inform, warn, fail, tellError, isYes };
