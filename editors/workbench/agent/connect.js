// Asks the person where the model is: the address of its server, the key for it, and which of its
// models answers.
const vscode = require("vscode");
const { serverOf, setting, firstOf } = require("./setup");

const ask = (title, prompt, more) =>
  vscode.window.showInputBox({ title, prompt, ignoreFocusOut: true, ...more });

// Keeps what they say (setup.js), once the server has answered. Gives `{ model, server }`, their
// names, or nothing if they have left it
async function connect(setup) {
  for (let address = setup.address(); ;) {
    address = await ask(
      "Where Is the Model?",
      "The address of a server that speaks the API that OpenAI began, as vLLM, SGLang, Ollama and most gateways do. What the agent reads of your netlists goes there.",
      { value: address, placeHolder: "http://server:8000/v1" },
    );
    if (!address || !address.trim()) return undefined;

    const server = serverOf(address);
    const had = await setup.keyFor(server);
    let key;
    let found;
    let why = had
      ? "There is one already. Leave this empty to keep it."
      : "It is kept in a folder that only you can open. Leave this empty if the server wants none.";
    do {
      key = await ask(`The Key for ${server}`, why, {
        password: true,
        validateInput: (text) => (/\s/.test(text.trim()) ? "A key has no spaces" : undefined),
      });
      if (key === undefined) return undefined;
      key = key.trim();
      found = await vscode.window.withProgress(
        {
          location: vscode.ProgressLocation.Notification,
          title: `Asking ${server} for its models`,
        },
        () => setup.look(address, key || had),
      );
      why = found.error && firstOf(found.error);
    } while (found.wantsKey);

    let model = "";
    if (found.error) {
      const what = firstOf(found.error);
      const way = await vscode.window.showWarningMessage(
        what,
        { modal: true, detail: found.error.slice(what.length).trim() },
        "Another Address",
        "Use It Anyway",
      );
      if (way === "Another Address") continue;
      model =
        way &&
        (await ask("The Name of the Model", "As the server knows it", { value: setting("model") }));
    } else if (found.models.length > 1) {
      model = await vscode.window.showQuickPick(found.models, {
        title: "Which Model Answers?",
        placeHolder: "With “/model” in the conversation you can take another one",
        ignoreFocusOut: true,
      });
    }
    if (model === undefined) return undefined;
    model = model.trim();
    await setup.keep({ address: found.address || address.trim(), key, model });
    return { model: model || found.models[0], server };
  }
}

module.exports = { connect };
