#!/bin/bash
# Builds the Circuit Workbench for Linux x64 and glibc 2.17 (CentOS 7 and later).
#
#     editors/workbench/build.sh [WORK_DIR]        default: editors/workbench/out
#
# Fetches VS Code 1.89.1, takes out everything but the file editor and the plugin system, adds the circuit
# plugin, the agent and the HSPICE plugin of this repository, and packs WORK_DIR/circuit-workbench-linux-x64.tar.gz.
# Needs: 8 GB of memory, 9 GB of disk, glibc 2.28 or later (CentOS 7 runs the package, but cannot build it), and
# apt install git curl cmake make pkg-config python3-venv binutils libx11-dev libxkbfile-dev. The rest is fetched,
# also the terminal page of the agent, by git from github.com/Lang0722/cli-tui.
set -euo pipefail
stop() { echo "$*" >&2; exit 1; }
glibc=$(getconf GNU_LIBC_VERSION | cut -d' ' -f2)
[ "$(printf '2.28\n%s\n' "$glibc" | sort -V | head -1)" = 2.28 ] || stop "This machine has glibc $glibc, and the build needs 2.28 or later. Build on Ubuntu 22.04, say: the package runs on CentOS 7."
missing=$(for tool in git curl cmake make pkg-config python3 readelf; do command -v $tool > /dev/null || printf ' %s' $tool; done)
[ -z "$missing" ] || stop "Not installed:$missing. The packages to install are in the first lines of $0."
pkg-config --exists x11 xkbfile || stop "The headers of X11 are not installed (libx11-dev libxkbfile-dev)."
VSCODE=1.89.1 NODE=18.18.2 YARN=1.22.22 ZIG=0.17.1 ELK=0.12.2 GO=1.27.5 XTERM=6.0.0 FIT=0.11.0
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../.." && pwd); mkdir -p "${1:-$here/out}"; work=$(cd "${1:-$here/out}" && pwd)
tools=$work/tools; src=$work/vscode; app=$work/VSCode-linux-x64; cores=$(nproc); mkdir -p "$tools"
say() { printf '\n== %s\n' "$*"; }
# downloads and caches stay in the work folder
export YARN_CACHE_FOLDER="$work/cache/yarn" npm_config_cache="$work/cache/npm" electron_config_cache="$work/cache/electron" ZIG_GLOBAL_CACHE_DIR="$work/cache/zig" PIP_NO_CACHE_DIR=1

say "tools: Node $NODE, yarn, zig $ZIG as the compiler for glibc 2.17"
if [ ! -x "$tools/node/bin/yarn" ]; then
  mkdir -p "$tools/node" "$tools/headers"
  curl -fsSL "https://nodejs.org/dist/v$NODE/node-v$NODE-linux-x64.tar.gz" | tar -xz -C "$tools/node" --strip-components=1
  curl -fsSL "https://nodejs.org/dist/v$NODE/node-v$NODE-headers.tar.gz" | tar -xz -C "$tools/headers" --strip-components=1
  "$tools/node/bin/node" "$tools/node/bin/npm" install --silent -g --prefix "$tools/node" "yarn@$YARN"
fi
# setuptools: node-gyp asks for distutils, which Python itself has no more since 3.12
"$tools/python/bin/python" -c 'import ziglang, setuptools' 2> /dev/null ||
  { python3 -m venv "$tools/python"; "$tools/python/bin/pip" install --quiet "ziglang==$ZIG" 'setuptools<81'; }
for tool in cc c++; do printf '#!/bin/sh\nexec "%s" -m ziglang %s -target x86_64-linux-gnu.2.17 "$@"\n' "$tools/python/bin/python" $tool > "$tools/zig-$tool"; done
printf '#!/bin/sh\nexec "%s" -m ziglang ar "$@"\n' "$tools/python/bin/python" > "$tools/zig-ar"; chmod +x "$tools"/zig-*

say "engine and language server of this repository"
cmake -S "$repo" -B "$work/engine" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$tools/zig-c++" > /dev/null
cmake --build "$work/engine" -j"$cores" --target netlist-lsp
rm -rf "$work/circuit-engine"; mkdir "$work/circuit-engine"
printf '%s\n' "$here"/circuit/engine/*.cc | xargs -P "$cores" -I{} sh -c '"$1" -std=c++17 -O2 -I"$2/include" -I"$2/src" -c "$3" -o "$4/$(basename "$3" .cc).o"' sh "$tools/zig-c++" "$repo" {} "$work/circuit-engine"
"$tools/zig-c++" -s "$work"/circuit-engine/*.o "$work/engine/libspice.a" -lpthread -o "$work/engine/circuit-engine"

say "the agent, with Go $GO"
if [ ! -x "$tools/go/bin/go" ]; then # from the place where Go itself fetches another version of it
  rm -rf "$tools/go" "$tools/new"; curl -fsSL -o "$work/go.zip" "https://proxy.golang.org/golang.org/toolchain/@v/v0.0.1-go$GO.linux-amd64.zip"
  python3 -m zipfile -e "$work/go.zip" "$tools/new"; chmod +x "$tools"/new/golang.org/*/bin/* "$tools"/new/golang.org/*/pkg/tool/*/*
  mv "$tools"/new/golang.org/toolchain@* "$tools/go"; rm -r "$tools/new" "$work/go.zip"
fi
# (without cgo a program needs no library at all. GOPRIVATE: cli-tui comes from GitHub itself, with the rights that git has there)
(cd "$here/agent/harness"; export PATH="$tools/go/bin:$PATH" GOTOOLCHAIN=local CGO_ENABLED=0 GOPRIVATE=github.com/Lang0722 GOFLAGS=-modcacherw GOPATH="$work/cache/go" GOCACHE="$work/cache/go-build"
  mkdir -p "$work/agent"; go build -trimpath -ldflags "-s -w" -o "$work/agent/" . agenttui/cmd/agenttui
  go list -deps -f '{{with .Module}}{{.Path}} {{.Dir}}{{end}}' . agenttui/cmd/agenttui | sort -u | while read -r name folder; do
    for file in "$folder"/LICENSE* "$folder"/NOTICE*; do [ ! -f "$file" ] || { printf '\n==== %s\n\n' "$name"; cat "$file"; }; done
  done > "$work/agent/LICENSES.txt")

[ -z "${HTTPS_PROXY:-}" ] || export ELECTRON_GET_USE_PROXY=1 GLOBAL_AGENT_HTTPS_PROXY="$HTTPS_PROXY"
export BUILD_SOURCEVERSION; BUILD_SOURCEVERSION=$(git -C "$repo" rev-parse HEAD) # the build id: without one the editor starts without its code cache
export PATH="$tools/node/bin:$PATH" ELECTRON_SKIP_BINARY_DOWNLOAD=1 PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1
cut=$(cat "$here"/cut/* <(echo "$VSCODE") | sha256sum) # after a change of the cut, the source is fetched again
if [ "$(cat "$src/.cut" 2> /dev/null)" != "$cut" ]; then
  say "VS Code $VSCODE, cut down to the file editor and the plugin system"
  rm -rf "$src"; git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$VSCODE" https://github.com/microsoft/vscode "$src"
  (cd "$src"; git rm -r --quiet --pathspec-from-file="$here/cut/removed.txt"; git apply --index "$here/cut/cut.patch"; echo "$cut" > .cut)
fi

if [ ! -f "$src/.modules" ]; then
  say "npm modules"
  for d in . build extensions extensions/{configuration-editing,json-language-features,json-language-features/server,references-view,search-result}; do
    (cd "$src/$d"; yarn install --ignore-scripts --frozen-lockfile --non-interactive --silent)
  done
  say "native modules, compiled for glibc 2.17"
  # clang refuses a constant of node-addon-api that gcc accepts
  find "$src/node_modules" -name napi.h -path '*node-addon-api/napi.h' -exec sed -i -z 's/static const napi_typedarray_type unknown_array_type\s*=\s*static_cast<napi_typedarray_type>(-1);/static inline const napi_typedarray_type unknown_array_type = static_cast<napi_typedarray_type>(-1);/' {} +
  for m in @parcel/watcher @vscode/spdlog @vscode/sqlite3 @vscode/policy-watcher native-is-elevated native-keymap native-watchdog; do
    (cd "$src/node_modules/$m"; export CC="$tools/zig-cc" CXX="$tools/zig-c++" AR="$tools/zig-ar" LINK="$tools/zig-c++"
      export npm_config_nodedir="$tools/headers" npm_config_python="$tools/python/bin/python"
      [ $m != native-keymap ] || export CFLAGS="-idirafter /usr/include" CXXFLAGS="-idirafter /usr/include" LDFLAGS="-L/usr/lib/x86_64-linux-gnu"
      node "$tools/node/lib/node_modules/npm/node_modules/node-gyp/bin/node-gyp.js" rebuild > "$work/$(basename $m).log" 2>&1 || { tail -20 "$work/$(basename $m).log"; exit 1; })
    echo "$m"
  done
  # the search program; its own installer asks the API of GitHub, which allows few calls
  curl -fsSL -o "$work/rg.tgz" https://github.com/microsoft/ripgrep-prebuilt/releases/download/v13.0.0-10/ripgrep-v13.0.0-10-x86_64-unknown-linux-musl.tar.gz
  echo "ef820a62c1d6fdc396646762ff0f0e47e127947073ed8b5aa4ceea8b61cb1659  $work/rg.tgz" | sha256sum --check --quiet
  mkdir -p "$src/node_modules/@vscode/ripgrep/bin"; tar -xzf "$work/rg.tgz" -C "$src/node_modules/@vscode/ripgrep/bin"
  touch "$src/.modules"
fi

say "compile and package"
(cd "$src"; rm -rf "$app"; node --max-old-space-size=8192 node_modules/gulp/bin/gulp.js vscode-linux-x64-min)

say "the three plugins"
find "$app/locales" -name '*.pak' ! -name en-US.pak -delete # texts of the browser part in 54 other languages; the editor itself is English
plugins=$app/resources/app/extensions
cp -r "$here/circuit" "$plugins/circuit"; rm -r "$plugins/circuit/engine"; install -D "$work/engine/circuit-engine" "$plugins/circuit/bin/circuit-engine"
(cd "$work"; npm pack --silent "elkjs@$ELK" > /dev/null; tar -xzf "elkjs-$ELK.tgz" -C "$plugins/circuit/media" --strip-components=2 package/lib/elk.bundled.js; tar -xzOf "elkjs-$ELK.tgz" package/LICENSE.md > "$plugins/circuit/media/elk.LICENSE.md")
cp -r "$here/agent" "$plugins/circuit-agent"; rm -r "$plugins"/circuit-agent/{harness,test}; install -D -t "$plugins/circuit-agent/bin" "$work"/agent/{circuit-agent,agenttui}; cp "$work/agent/LICENSES.txt" "$plugins/circuit-agent/bin"
(cd "$work"; npm pack --silent "@xterm/xterm@$XTERM" "@xterm/addon-fit@$FIT" > /dev/null; for file in xterm-xterm-$XTERM:lib/xterm.js xterm-xterm-$XTERM:css/xterm.css xterm-addon-fit-$FIT:lib/addon-fit.js; do
  tar -xzOf "${file%:*}.tgz" "package/${file#*:}" > "$plugins/circuit-agent/media/$(basename "$file")"; done; tar -xzOf "xterm-xterm-$XTERM.tgz" package/LICENSE > "$plugins/circuit-agent/media/xterm.LICENSE")
cp -r "$repo/editors/vscode" "$plugins/hspice-netlist"; (cd "$plugins/hspice-netlist"; npm ci --omit=dev --silent); install -s -D "$work/engine/netlist-lsp" "$plugins/hspice-netlist/server/netlist-lsp"

say "check: nothing in the package may ask for more than glibc 2.17"
python3 "$here/check/glibc.py" "$app"
tar -C "$work" --owner=0 --group=0 --transform 's/^VSCode-linux-x64/circuit-workbench/' -czf "$work/circuit-workbench-linux-x64.tar.gz" VSCode-linux-x64
ls -lh "$work/circuit-workbench-linux-x64.tar.gz"
