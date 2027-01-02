#!/bin/bash
# Builds the Circuit Workbench for Linux x64 and glibc 2.17 (CentOS 7 and later). It fetches nothing: all that the
# program is made of is in this repository, in third_party/workbench and agent/harness/vendor.
#
#     editors/workbench/build.sh [WORK_DIR]        default: editors/workbench/out
#
# Cuts VS Code down to the file editor and the plugin system, adds the circuit plugin, the agent and the HSPICE plugin,
# and packs WORK_DIR/circuit-workbench-linux-x64.tar.gz. Needs an x86_64 Linux, CentOS 7 or later, with bash, tar, gzip
# and xz; 6 GB of memory and 3 GB of disk.
#
# Each step makes a folder in WORK_DIR whose name ends with a checksum of all that it is made from. So the next build
# does only what has changed. WORK_DIR/latest has a link to the newest folder of each step. Nothing is deleted: when old
# folders take too much space, delete WORK_DIR.
set -euo pipefail
# the tools for chip design set libraries, headers and programs of their own in the shell of their users: the build sees none of it
# (SUDO_UID: with sudo, git takes a clone of the person who has called it for a safe one)
[ -n "${WORKBENCH_BUILD:-}" ] || exec env -i WORKBENCH_BUILD=1 PATH="/usr/bin:/bin:$PATH" HOME="${HOME:-/}" TMPDIR="${TMPDIR:-/tmp}" ${SUDO_UID:+SUDO_UID="$SUDO_UID"} LC_ALL=C bash "$0" "$@"
umask 022 # (what is made here can be read by all, and so can the package: its files can come from a clone that is private)
stop() { echo "$*" >&2; exit 1; }
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../.." && pwd); parts=$repo/third_party/workbench
mkdir -p "${1:-$here/out}"/{cache,latest}; work=$(cd "${1:-$here/out}" && pwd); export ZIG_GLOBAL_CACHE_DIR=$work/cache
[ "$(uname -sm)" = "Linux x86_64" ] || stop "This builds only on Linux x86_64."
for tool in tar gzip xz; do command -v $tool > /dev/null || stop "$tool is not installed."; done
# git knows which files belong to the program: any other can be private, or be left there by an editor. Without git, as in an
# archive of the source, it is all of them. (That of CentOS 7 writes "Not a git repository")
isClone=""
if command -v git > /dev/null; then
  if said=$(cd "$here"; git ls-files build.sh 2>&1); then [[ $said != *build.sh ]] || isClone=yes
  elif [[ ${said,,} != *"not a git repository"* ]]; then stop "git has to tell which files belong to the program, and it does not read this clone. $said"; fi
fi
[ -n "$isClone" ] || echo "git does not know this folder: all files in the folders of the plugins go into the package."
# one build at a time in this folder: the next one waits, and finds the work done. (1: another one has the lock. Some
# shared disks have no locks at all)
exec 9> "$work/lock"; flock -n 9 || [ $? != 1 ] || { echo "Another build works in $work. This one waits for it."; flock 9; }
. "$here/make/jobs.sh"

sum() { sha256sum | cut -c1-12; }
# files PATH...: a checksum of the files there, with their names, and of the archives
files() { (cd "$repo"; find third_party/workbench/SHA256SUMS "$@" -type f ! -path 'editors/vscode/node_modules/*' ! -path 'editors/vscode/server/*' -print0 | LC_ALL=C sort -z | xargs -0 sha256sum) | sum; }
# step NAME CHECKSUM COMMAND...: the folder NAME-CHECKSUM, made by the command, which gets an empty folder to fill
step() {
  local name=$1 to=$work/$1-$2 new; shift 2
  if [ ! -d "$to" ]; then new=$(mktemp -d "$work/unfinished.XXXXXX"); chmod 755 "$new"; "$@" "$new"; mv -T "$new" "$to"; fi
  ln -sfn "../${to##*/}" "$work/latest/$name"
}
# known FOLDER...: the names of the files there that belong to the program, each with a zero byte behind it
known() { for folder; do (cd "$folder"; if [ -n "$isClone" ]; then git ls-files -z; else find * -type f -print0; fi); done; }
# take FOLDER TO LEFT_OUT: copies them, but for those folders in it, and names what it leaves there because git does not know it
take() (
  mkdir -p "$2"; cd "$1"
  known . | while IFS= read -rd '' file; do [[ $file =~ ^($3)/ || ! -e $file ]] || printf '%s\0' "$file"; done | tar --null --files-from=- -cf - | tar -xf - -C "$2"
  [ -z "$isClone" ] || git ls-files --others --exclude-standard | while read -r file; do
    [[ $file =~ ^($3)/ ]] || echo "  not packed, because git does not know it: ${1#"$repo"/}/$file"; done
)

printf '\n== unpack the compilers, Node, Electron, the source of VS Code and the npm modules\n'
(cd "$parts"; sha256sum --check --quiet SHA256SUMS) || stop "The files in third_party/workbench are not complete."
unpack() { tar --warning=no-timestamp -xJf "$parts/$1" -C "$2"; } # (all files in there are of 1970)
while read -r checksum file; do name=${file%%.*}; declare "$name=$work/$name-${checksum:0:12}"; also step "$name" "${checksum:0:12}" unpack "$file"; done < "$parts/SHA256SUMS"
all
zig=$zig/zig headers=$node node=$node/bin/node

printf '\n== the engine and the two servers, for editors and for agents\n'
id=$(files CMakeLists.txt include src tools/netlist_{lsp,mcp}.cc editors/workbench/circuit/engine editors/workbench/make/compile.sh); engine=engine-$id
step engine "$id" "$here/make/compile.sh" engine "$zig"

printf '\n== Git, which keeps the history of the netlists\n'
id=$(files editors/workbench/make/compile.sh); history=history-$id
step history "$id" "$here/make/compile.sh" git "$zig" "$git"

printf '\n== the programs of the agent\n'
agent() (
  cd "$here/agent/harness"; cores=$(nproc)
  # (Go keeps notes in HOME. Without cgo a program needs no library at all)
  export HOME=$work/cache GOCACHE=$work/cache/go GOTMPDIR=$work/cache GOROOT=$go GOENV=off GOTOOLCHAIN=local GOPROXY=off GOMAXPROCS=$((cores < 16 ? cores : 16)) CGO_ENABLED=0
  "$go/bin/go" build -mod=vendor -trimpath -buildvcs=false -ldflags "-s -w" -o "$1/" . agenttui/cmd/agenttui
  { printf '==== Go\n\n'; cat "$go/LICENSE"
    find vendor -type f \( -name 'LICENSE*' -o -name 'NOTICE*' -o -name 'COPYING*' \) | sort | while read -r file; do printf '\n==== %s\n\n' "${file#vendor/}"; cat "$file"; done; } > "$1/LICENSES.txt"
)
id=$(files editors/workbench/agent/harness editors/workbench/build.sh); agent=agent-$id
step agent "$id" agent

printf '\n== the parser of simulation results, with a Python of its own\n'
results() {
  local own=$1/python/lib/python3.13 parser=$repo/third_party/spice_result_parser
  cp -r "$python" "$1/python"; take "$parser/src/spice_result_parser" "$own/site-packages/spice_result_parser" ""; cp "$parser"/LICENSE* "$own/site-packages/spice_result_parser"
  # what Python compiles comes with it, for a program folder that cannot be written; without dates, which copies change.
  # (-B: this Python itself writes none of what it loads for that. Those would have dates, and the path of this folder)
  "$1/python/bin/python3.13" -I -B -m compileall -q -j 0 -s "$1/python" --invalidation-mode unchecked-hash "$own"
  cat > "$1/srp-mcp" << 'END'
#!/bin/sh
# The parser of simulation results as an MCP server on stdio. Its Python sees none of another one that the person has.
# matplotlib keeps a list of fonts, in a folder of its own: the style that the person has set is for other plots.
unset MATPLOTLIBRC
export OPENBLAS_NUM_THREADS=1 MPLBACKEND=Agg MPLCONFIGDIR="${XDG_CACHE_HOME:-$HOME/.cache}/circuit-agent/matplotlib"
# LD_LIBRARY_PATH names the libraries of design tools, and some are too old for numpy. The loader takes the empty path in
# its place; the variable itself stays as it is, for WaveView.
exec /lib64/ld-linux-x86-64.so.2 --library-path "" "$(dirname "$(readlink -f "$0")")/python/bin/python3.13" -I -X utf8 -m spice_result_parser.mcp_server
END
  chmod +x "$1/srp-mcp"
  # what its tools are, from the server itself: so the agent knows them before it needs one, and it is clear that the server starts
  "$1/python/bin/python3.13" -I -c 'import asyncio, json
from spice_result_parser.mcp_server import server
print(json.dumps([tool.model_dump(exclude_none=True, by_alias=True) for tool in asyncio.run(server.list_tools())], indent=1))' > "$1/tools.json"
}
id=$(echo "$(files third_party/spice_result_parser editors/workbench/build.sh) $(known "$repo/third_party/spice_result_parser" | sum)" | sum); results=results-$id
step results "$id" results

printf '\n== VS Code, cut down to the file editor and the plugin system\n'
editor() {
  mkdir "$1/source"; cp -r "$vscode/." "$modules/editor/." "$1/source"; cp "$font"/* "$1/source/src/vs/workbench/browser/media"
  "$node" "$here/make/patch.js" "$1/source" "$here/cut/cut.patch"
  "$here/make/compile.sh" modules "$zig" "$headers" "$1/source"
  "$node" --max-old-space-size=8192 "$here/make/editor.js" "$1/source" "$electron" "$1/program"
}
id=$(echo "$(files third_party/workbench/x11 editors/workbench/cut/cut.patch editors/workbench/make/{compile.sh,jobs.sh,editor.js,patch.js}) $(declare -f editor)" | sum); editor=editor-$id
step editor "$id" editor

printf '\n== the four plugins\n'
cmp --quiet "$repo/editors/vscode/package-lock.json" "$modules/hspice-netlist/package-lock.json" ||
  stop "editors/vscode/package-lock.json names other modules than third_party/workbench has. Run editors/workbench/vendor.sh."
# the build id, by which the editor also knows its code cache: the commit, or a checksum if this is not exactly a commit
commit=$(cd "$repo"; git diff --quiet HEAD 2> /dev/null && git rev-parse HEAD) || commit=$(echo "$engine $editor" | sha1sum | cut -c1-40)
package() {
  local app=$1/circuit-workbench plugins=$1/circuit-workbench/resources/app/extensions
  cp -al "$work/$editor/program" "$app" # as links: the files of the editor are there once
  take "$here/circuit" "$plugins/circuit" "engine|test"; cp -r "$modules/circuit" "$plugins"
  take "$here/picture-viewer" "$plugins/picture-viewer" ""
  take "$here/agent" "$plugins/circuit-agent" "harness|test"; cp "$xterm"/* "$font"/* "$plugins/circuit-agent/media"
  take "$repo/editors/vscode" "$plugins/hspice-netlist" "node_modules|server"; cp -r "$modules/hspice-netlist" "$plugins"
  install -D "$work/$engine/circuit-engine" "$plugins/circuit/bin/circuit-engine"; install -D "$work/$engine/netlist-lsp" "$plugins/hspice-netlist/server/netlist-lsp"
  # (the GPL 2 wants that the source of Git goes with it)
  install "$work/$history/git" "$plugins/circuit/bin/git"; cat "$git"/{COPYING,zlib/LICENSE} > "$plugins/circuit/bin/git.LICENSE.txt"; cp "$parts/git.tar.xz" "$plugins/circuit/bin/git.source.tar.xz"
  mkdir "$plugins/circuit-agent/bin"; cp "$work/$agent"/{circuit-agent,agenttui,LICENSES.txt} "$work/$engine/netlist-mcp" "$plugins/circuit-agent/bin"; cp -al "$work/$results" "$plugins/circuit-agent/bin/results"
  sed -i "s/@@COMMIT@@/$commit/; s/@@DATE@@/$(date -u +%FT%TZ)/" "$app/resources/app/product.json"
  printf '\n== check: nothing in the package may ask for more than glibc 2.17\n'
  "$node" "$here/make/glibc.js" "$app"
  tar -C "$1" --owner=0 --group=0 --mode=a+rX,go-w -czf "$1/circuit-workbench-linux-x64.tar.gz" circuit-workbench
}
id=$(echo "$engine $history $agent $results $editor $commit $(files editors/workbench/{circuit,agent,picture-viewer} editors/vscode editors/workbench/{build.sh,make/glibc.js}) $(known "$here"/{circuit,agent,picture-viewer} "$repo/editors/vscode" | sum)" | sum)
step program "$id" package
ln -f "$work/program-$id/circuit-workbench-linux-x64.tar.gz" "$work/circuit-workbench-linux-x64.tar.gz"
printf '\nTo start it: %s\n' "$work/latest/program/circuit-workbench/bin/circuit-workbench"; ls -lh "$work/circuit-workbench-linux-x64.tar.gz"
