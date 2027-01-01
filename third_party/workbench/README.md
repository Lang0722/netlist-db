# What the Circuit Workbench is made of

`editors/workbench/build.sh` builds the program from this folder and from the
sources of this repository, and fetches nothing. The Go modules of the agent are
beside its source, where Go looks for them.

| File | What | Version | From | Licence |
| --- | --- | --- | --- | --- |
| `vscode.tar.xz` | The source of VS Code, without the files that `editors/workbench/cut/removed.txt` names. The build applies `cut/cut.patch` to it | 1.89.1, commit `dc96b837` | https://github.com/microsoft/vscode | MIT |
| `electron.tar.xz` | Electron, the browser part and the Node of the editor, without its texts in other languages | 28.2.8 | https://github.com/electron/electron | MIT; `LICENSES.chromium.html` in it has those of Chromium and its libraries. `libffmpeg.so` is under the LGPL 2.1 |
| `zig.tar.xz` | zig, a C and C++ compiler (Clang 16) that brings the headers and the link libraries of glibc. Only what it needs for x86_64 and glibc, with one header corrected by `editors/workbench/make/zig.patch` | 0.11.0 | https://pypi.org/project/ziglang | MIT. LLVM and its libraries: Apache 2.0 with the LLVM exception. The headers of glibc: LGPL 2.1; those of Linux: GPL 2 with the exception for programs that call the system |
| `node.tar.xz` | Node, which runs the build. Compiled for glibc 2.17 | 18.18.2 | https://pypi.org/project/nodejs-wheel | MIT; `LICENSE` in it has those of its libraries |
| `modules.tar.xz`, `editor/` | The npm modules that VS Code needs while it runs and to be built, and ripgrep, its search program | as in the files `yarn.lock` of VS Code; ripgrep 13.0.0-10 | https://registry.npmjs.org, https://github.com/microsoft/ripgrep-prebuilt | of each module in its folder; nearly all MIT, ISC or BSD. `jschardet`: LGPL 2.1; `caniuse-lite`: CC BY 4.0, by caniuse.com |
| `modules.tar.xz`, `circuit/` | elkjs, which places the symbols of a drawing | 0.12.2 | https://github.com/kieler/elkjs | EPL 2.0 |
| `modules.tar.xz`, `hspice-netlist/` | The npm modules of the HSPICE plugin | as in `editors/vscode/package-lock.json` | https://registry.npmjs.org | MIT, ISC |
| `go.tar.xz` | Go, which compiles the programs of the agent. Without its own source, its tests and the tools that a build does not run | 1.27.5 | https://proxy.golang.org, the module `golang.org/toolchain` | BSD 3-clause |
| `git.tar.xz` | The source of Git, which keeps the history of the netlists, and of zlib, which packs for it. Without documentation, tests, translations, scripts and the programs for a network | 2.55.0; zlib 1.3.2 | https://git-scm.com and https://zlib.net, as the archive of Ubuntu has them | GPL 2, parts of it LGPL 2.1, in its files `COPYING` and `LGPL-2.1`; the package that `build.sh` makes has this source with it. zlib: its own, like MIT |
| `python.tar.xz` | Python, which runs the parser of simulation results (`third_party/spice_result_parser`), with the packages that this one needs: numpy, matplotlib, mcp and theirs. Compiled for glibc 2.17. Without tests, windows, databases, and the kinds of pictures and fonts that no plot of the parser uses | 3.13.18, build 20261215; numpy 2.2.6, matplotlib 3.11.2, mcp 1.30.0, the others as in `editors/workbench/make/python.txt` | https://github.com/astral-sh/python-build-standalone, https://pypi.org | PSF 2.0; `licenses/` in it has those of its libraries. Of each package in its folder `*.dist-info`: BSD, MIT, Apache 2.0, PSF, MPL 2.0 (certifi) and alike |
| `xterm.tar.xz` | xterm.js, the terminal on the page of the agent | 6.0.0, its addon-fit 0.11.0 | https://github.com/xtermjs/xterm.js | MIT |
| `font.tar.xz` | JetBrains Mono, regular, italic and bold: the font of the text and of that terminal | 2.211, in the npm package `@expo-google-fonts/jetbrains-mono` 0.4.1 | https://github.com/JetBrains/JetBrainsMono | OFL 1.1 |
| `x11/` | Eleven headers of X11, for the module that reads the keyboard | libX11 1.8.7, xorgproto 2023.2, libxkbfile 1.1.0 | the packages `libx11-dev`, `x11proto-dev` and `libxkbfile-dev` of Ubuntu 24.04 | MIT and alike, in each file |
| `editors/workbench/agent/harness/vendor/` | The Go modules of the agent, and cli-tui, whose program draws the terminal page | as in `go.mod` beside it | https://proxy.golang.org, https://github.com/Lang0722/cli-tui | of each module in its folder: MIT, BSD and Apache 2.0. cli-tui belongs to the owner of this repository |

`SHA256SUMS` has the checksums of the archives, and the build compares them.

To update, change the version in `editors/workbench/vendor.sh` and run it. It
fetches everything, compares it with the checksums in it, and packs it anew. An
archive whose content is the same comes out the same, so git shows what is new.
After a change of `cut/removed.txt`, of a list of modules in `cut/cut.patch` or of
the modules of the HSPICE plugin it has to run too.

For the modules of the agent, change `editors/workbench/agent/harness/go.mod` and
run `go mod tidy && go mod vendor` there. When the two do not fit, the build stops
and says so.
