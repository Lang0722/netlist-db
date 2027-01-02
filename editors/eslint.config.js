// What the JavaScript of the plugins must not have: `npm ci && npm run lint` in this folder, as each
// pull request does it. These rules find mistakes, such as a name that nobody has defined. How the
// code looks is the matter of prettier: `npm run format` writes it.
const fs = require("fs");
const path = require("path");
const espree = require("espree");
const js = require("@eslint/js");
const globals = require("globals");

// The names that a declaration makes: `a`, `{ a, b: c }` or `[a, b]`
function namesOf(pattern) {
  if (pattern.type === "Identifier") return [pattern.name];
  if (pattern.type === "ObjectPattern") {
    return pattern.properties.flatMap(({ value }) => namesOf(value));
  }
  return pattern.elements.flatMap(namesOf);
}
// The scripts of a page are no modules: media/page.html loads them one after the other, and they share their names
function namesIn(folder) {
  const names = [];
  const files = fs.readdirSync(path.join(__dirname, folder)).filter((one) => one.endsWith(".js"));
  for (const file of files) {
    const text = fs.readFileSync(path.join(__dirname, folder, file), "utf8");
    for (const { type, id, declarations = [] } of espree.parse(text, { ecmaVersion: 2023 }).body) {
      if (type === "FunctionDeclaration" || type === "ClassDeclaration") names.push(id.name);
      names.push(...declarations.flatMap((one) => namesOf(one.id)));
    }
  }
  return Object.fromEntries(names.map((name) => [name, "writable"]));
}
// (page.html itself defines `api`, and loads the others from the packages that have them)
const OF_PAGE = { api: "readonly", ELK: "readonly", Terminal: "readonly", FitAddon: "readonly" };
const PAGES = ["workbench/circuit/media", "workbench/agent/media"];

module.exports = [
  { ignores: ["**/node_modules/", "workbench/out/", "vscode/server/"] },
  js.configs.recommended,
  {
    files: ["**/*.js"],
    linterOptions: { reportUnusedDisableDirectives: "error" },
    languageOptions: { ecmaVersion: 2023, sourceType: "commonjs", globals: globals.node },
    rules: {
      "array-callback-return": "error",
      curly: ["error", "multi-line"],
      eqeqeq: "error",
      "no-control-regex": "off", // (what comes from a terminal or from a file has such characters)
      "no-empty": ["error", { allowEmptyCatch: true }],
      "no-implied-eval": "error",
      "no-self-compare": "error",
      "no-throw-literal": "error",
      "no-unused-expressions": "error",
      "no-unused-vars": [
        "error",
        { argsIgnorePattern: "^_", destructuredArrayIgnorePattern: "^_", ignoreRestSiblings: true },
      ],
      "no-useless-return": "error",
      "no-var": "error",
      "one-var": ["error", "never"],
      "prefer-const": ["error", { destructuring: "all" }],
    },
  },
  ...PAGES.map((folder) => ({
    files: [`${folder}/*.js`],
    // (some of them are also loaded by Node: for the pictures in a hover, and for the tests)
    languageOptions: {
      sourceType: "script",
      globals: {
        ...globals.browser,
        ...OF_PAGE,
        module: "readonly",
        require: "readonly",
        ...namesIn(folder),
      },
    },
    // (what nobody uses in its own file, another one of the page does)
    rules: {
      "no-redeclare": "off",
      "no-unused-vars": [
        "error",
        { vars: "local", argsIgnorePattern: "^_", ignoreRestSiblings: true },
      ],
    },
  })),
];
