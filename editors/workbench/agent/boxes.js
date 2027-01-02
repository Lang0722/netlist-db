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

module.exports = { inform, warn, fail };
