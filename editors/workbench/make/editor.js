// Compiles the cut VS Code with its plugins and puts the program together, in a new folder:
//
//     node editor.js SOURCE ELECTRON PROGRAM
//
// The compiler, the bundler and the shrinker are those of VS Code, in SOURCE/build/lib. This file
// stands for its gulp files, which make seven programs for three systems and fetch parts of them
// while they run.
"use strict";
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");
const [source, electron, program] = process.argv.slice(2).map((f) => path.resolve(f));
if (!program) {
  console.error("node editor.js SOURCE ELECTRON PROGRAM");
  process.exit(2);
}
process.chdir(source);
process.on("unhandledRejection", (error) => {
  console.error(error);
  process.exit(1);
});
require("events").EventEmitter.defaultMaxListeners = 100;
// (else it asks for a newer list of browsers; the program has only one)
process.env.BROWSERSLIST_IGNORE_OLD_DATA = "1";

// modules, as the files there see them
const need = require("module").createRequire(path.join(source, "build", "lib", "x.js"));
const minimatch = need("minimatch");
const jsonc = need("jsonc-parser");
const webpack = need("webpack");
const { series } = need("./task");
const compilation = need("./compilation");
const optimize = need("./optimize");
const entry = need("../../src/buildfile");
const product = json("product.json");
const started = Date.now();

function json(file) {
  return JSON.parse(fs.readFileSync(file, "utf8"));
}
function say(text) {
  console.log(`${String(Math.round((Date.now() - started) / 1000)).padStart(4)} s  ${text}`);
}
/** The files below a folder, sorted. */
function list(dir, at = "") {
  return fs
    .readdirSync(path.join(dir, at), { withFileTypes: true })
    .sort((a, b) => (a.name < b.name ? -1 : 1))
    .flatMap((e) => (e.isDirectory() ? list(dir, path.join(at, e.name)) : [path.join(at, e.name)]));
}
function put(file, contents, mode = 0o644) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, contents);
  fs.chmodSync(file, mode);
}
function copy(from, to, mode = fs.statSync(from).mode & 0o111 ? 0o755 : 0o644) {
  fs.mkdirSync(path.dirname(to), { recursive: true });
  fs.copyFileSync(from, to);
  fs.chmodSync(to, mode);
}

/** src → out-build: TypeScript to JavaScript, and the texts taken out of the code. */
const compile = series(
  compilation.compileApiProposalNamesTask,
  compilation.compileTask("src", "out-build", true),
  optimize.optimizeLoaderTask("out-build", "out-build", true),
);

/** out-build → out-vscode → out-vscode-min: one file for each part of the program, then without spaces and comments. */
const bundle = series(
  optimize.optimizeTask({
    out: "out-vscode",
    amd: {
      src: "out-build",
      loaderConfig: optimize.loaderConfig(),
      entryPoints: [
        entry.entrypoint("vs/workbench/workbench.desktop.main"),
        entry.base,
        entry.workerExtensionHost,
        entry.workerProfileAnalysis,
        entry.workbenchDesktop,
        entry.code,
      ].flat(),
      resources: [
        "out-build/bootstrap.js",
        "out-build/bootstrap-fork.js",
        "out-build/bootstrap-amd.js",
        "out-build/bootstrap-node.js",
        "out-build/bootstrap-window.js",
        "out-build/vs/**/*.{svg,png,html,jpg,mp3}",
        "!out-build/vs/code/browser/**/*.html",
        "!out-build/vs/code/**/*-dev.html",
        "!out-build/vs/editor/standalone/**/*.svg",
        "out-build/vs/base/common/performance.js",
        "out-build/vs/base/node/{stdForkStart.js,terminateProcess.sh,cpuUsage.sh,ps.sh}",
        "out-build/vs/base/browser/ui/codicons/codicon/**",
        "out-build/vs/base/parts/sandbox/electron-sandbox/{preload,preload-aux}.js",
        "out-build/vs/workbench/browser/media/{*-theme.css,JetBrainsMono*}",
        "out-build/vs/workbench/contrib/webview/browser/pre/*.js",
        "out-build/vs/**/markdown.css",
        "!**/test/**",
      ],
    },
    commonJS: {
      src: "out-build",
      entryPoints: ["out-build/main.js", "out-build/cli.js"],
      platform: "node",
      external: ["electron", "minimist", "../product.json", "../package.json"],
    },
    // the start of a window: these files build on each other, in this order
    manual: [
      {
        src: [
          "out-build/bootstrap.js",
          "out-build/vs/loader.js",
          "out-build/bootstrap-window.js",
          "out-build/vs/code/electron-sandbox/workbench/workbench.js",
        ],
        out: "vs/code/electron-sandbox/workbench/workbench.js",
      },
    ],
  }),
  optimize.minifyTask("out-vscode"),
);

/** extensions/NAME → app/extensions/NAME: a plugin with code becomes one file, and JSON loses its spaces and comments. */
async function plugin(from, to) {
  const own = path.join(from, ".vscodeignore");
  const out = [
    ".vscodeignore",
    "yarn.lock",
    "CONTRIBUTING.md",
    "node_modules",
    ...(fs.existsSync(own)
      ? fs
          .readFileSync(own, "utf8")
          .split("\n")
          .map((line) => line.trim())
          .filter(Boolean)
      : []),
  ];
  const files = list(from).filter(
    (f) =>
      !out.some(
        (pattern) =>
          minimatch(f, pattern, { dot: true }) || minimatch(f, pattern + "/**", { dot: true }),
      ),
  );
  for (const f of files) copy(path.join(from, f), path.join(to, f));
  const configs = list(from).filter(
    (f) => path.basename(f) === "extension.webpack.config.js" && !f.includes("node_modules"),
  );
  for (const file of configs) {
    const config = require(path.resolve(from, file));
    config.mode = "production";
    config.devtool = false;
    config.output.path = path.join(to, path.relative(path.resolve(from), config.output.path));
    await new Promise((resolve, reject) =>
      webpack(config, (error, stats) =>
        error || stats.hasErrors() || stats.hasWarnings()
          ? reject(error || new Error(stats.toString("errors-warnings")))
          : resolve(),
      ),
    );
  }
  for (const f of list(to).filter((f) => /\.(json|code-snippets)$/.test(f))) {
    const errors = [];
    const value = jsonc.parse(fs.readFileSync(path.join(to, f), "utf8"), errors, {
      allowTrailingComma: true,
    });
    if (configs.length && f === "package.json") {
      delete value.scripts;
      delete value.dependencies;
      delete value.devDependencies;
      value.main = value.main.replace("/out/", "/dist/");
    }
    if (!errors.length) fs.writeFileSync(path.join(to, f), JSON.stringify(value));
  }
}

/** The modules that the editor loads while it runs: the dependencies of package.json, and theirs. */
function modules() {
  const found = new Set();
  (function visit(dir) {
    const { dependencies, optionalDependencies } = json(path.join(dir, "package.json"));
    for (const name of Object.keys({ ...dependencies, ...optionalDependencies })) {
      let at = dir;
      while (at !== "." && !fs.existsSync(path.join(at, "node_modules", name))) {
        at = path.dirname(at);
      }
      const module = path.join(at, "node_modules", name);
      if (!found.has(module) && fs.existsSync(module)) {
        found.add(module);
        visit(module);
      }
    }
  })(".");
  return [...found].sort();
}

/** app/node_modules.asar: all modules in one file. What the system has to open itself lies beside it. */
function pack(app) {
  const rules = [".moduleignore", ".moduleignore.linux"]
    .flatMap((f) => fs.readFileSync(path.join("build", f), "utf8").split("\n"))
    .map((line) => line.trim())
    .filter((line) => line && !line.startsWith("#"));
  const match = (file, negated) =>
    rules.some(
      (rule) =>
        rule.startsWith("!") === negated &&
        minimatch(file, "**/node_modules/" + rule.slice(negated ? 1 : 0)),
    );
  const header = { files: {} };
  const parts = [];
  let offset = 0;
  for (const module of modules()) {
    for (const f of list(module)) {
      const file = path.join(module, f);
      const name = file.slice("node_modules/".length);
      if (
        /^node_modules\/|\/node_modules\//.test(f) ||
        /(^|\/)(\.|tests?\/)/.test(f) ||
        /(\.js\.map|package-lock\.json|yarn\.lock)$/.test(f) ||
        (match(file, false) && !match(file, true))
      ) {
        continue;
      }
      const steps = name.split("/");
      const last = steps.pop();
      const executable = fs.statSync(file).mode & 0o100 ? { executable: true } : {};
      const folder = steps.reduce((at, step) => (at.files[step] ??= { files: {} }), header);
      let contents = fs.readFileSync(file);
      if (/\.(node|wasm)$/.test(f) || name.startsWith("@vscode/ripgrep/bin/")) {
        folder.files[last] = { size: contents.length, unpacked: true };
        copy(file, path.join(app, "node_modules.asar.unpacked", name));
        continue;
      }
      if (f.endsWith(".js")) {
        contents = Buffer.from(contents.toString().replace(/\n\/\/# sourceMappingURL=.*$/gm, ""));
      }
      folder.files[last] = { size: contents.length, offset: String(offset), ...executable };
      parts.push(contents);
      offset += contents.length;
    }
  }
  const text = Buffer.from(JSON.stringify(header));
  const padded = (text.length + 3) & ~3;
  const head = Buffer.alloc(16 + padded);
  [4, 8 + padded, 4 + padded, text.length].forEach((n, i) => head.writeUInt32LE(n, 4 * i));
  text.copy(head, 16);
  put(path.join(app, "node_modules.asar"), Buffer.concat([head, ...parts]));
}

/** Electron with the program name, and in it the editor. */
function assemble(app) {
  for (const f of list(electron).filter((f) => !/^(LICENSE|version|resources\/.*)$/.test(f))) {
    copy(
      path.join(electron, f),
      path.join(program, f === "electron" ? product.applicationName : f),
      f === "chrome-sandbox" ? 0o4755 : undefined,
    );
  }
  for (const f of list("out-vscode-min").filter((f) => !/\.map$/.test(f))) {
    copy(
      path.join("out-vscode-min", f),
      path.join(app, "out", f),
      f.endsWith(".sh") ? 0o755 : 0o644,
    );
  }
  copy("src/vscode-dts/vscode.d.ts", path.join(app, "out/vscode-dts/vscode.d.ts"));
  for (const f of [product.licenseFileName, "ThirdPartyNotices.txt", "resources/linux/code.png"]) {
    copy(f, path.join(app, f), 0o644);
  }
  pack(app);
  const { scripts, devDependencies, ...manifest } = json("package.json");
  const { version } = manifest;
  put(
    path.join(app, "package.json"),
    JSON.stringify(
      {
        ...manifest,
        name: product.nameShort,
        desktopName: product.applicationName + "-url-handler.desktop",
      },
      null,
      "\t",
    ) + "\n",
  );
  const checksums = Object.fromEntries(
    [
      "vs/base/parts/sandbox/electron-sandbox/preload.js",
      "vs/workbench/workbench.desktop.main.js",
      "vs/workbench/workbench.desktop.main.css",
      "vs/workbench/api/node/extensionHostProcess.js",
      "vs/code/electron-sandbox/workbench/workbench.html",
      "vs/code/electron-sandbox/workbench/workbench.js",
    ].map((f) => [
      f,
      crypto
        .createHash("sha256")
        .update(fs.readFileSync(path.join(app, "out", f)))
        .digest("base64")
        .replace(/=+$/, ""),
    ]),
  );
  put(
    path.join(app, "product.json"),
    JSON.stringify(
      { ...product, commit: "@@COMMIT@@", date: "@@DATE@@", checksums, version },
      null,
      "\t",
    ) + "\n",
  );
  const filled = (file) =>
    fs
      .readFileSync(file, "utf8")
      .replaceAll("@@APPNAME@@", product.applicationName)
      .replaceAll("@@PRODNAME@@", product.nameLong);
  put(
    path.join(program, "bin", product.applicationName),
    filled("resources/linux/bin/code.sh"),
    0o755,
  );
  put(
    path.join(program, "resources/completions/bash", product.applicationName),
    filled("resources/completions/bash/code"),
  );
  put(
    path.join(program, "resources/completions/zsh", "_" + product.applicationName),
    filled("resources/completions/zsh/_code"),
  );
}

(async () => {
  const app = path.join(program, "resources", "app");
  say("compile the editor");
  await compile();
  say("bundle the editor");
  await bundle();
  say("put the program together");
  assemble(app);
  say("plugins of the editor");
  for (const name of fs
    .readdirSync("extensions")
    .filter(
      (name) =>
        fs.existsSync(path.join("extensions", name, "package.json")) && name !== "node_modules",
    )) {
    await plugin(path.join("extensions", name), path.join(app, "extensions", name));
  }
  say("done");
})();
