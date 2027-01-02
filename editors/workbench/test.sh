#!/bin/bash
# Builds what the tests of the workbench need, with the compilers of this computer, and runs them. It needs no package
# of build.sh:
#
#     editors/workbench/test.sh [PART]...        build programs window agent, where none is named
#
#     build      the engine and the programs of the agent, into build/ of the repository
#     parser     the parser of simulation results, into build/ too. It needs Python 3.13 and the network
#     programs   checks the programs of the agent with gofmt and go vet, and runs their tests (agent/harness)
#     window     runs those of the window (circuit/test)
#     agent      runs those of the agent beside it (agent/test). Without the part "parser", they leave out what reads a
#                result, and without hspice in the PATH, what simulates
#
# Needs CMake with a C++ compiler, Go 1.26, Node 22 and git. CIRCUIT_ENGINE, CIRCUIT_GIT, CIRCUIT_AGENT, AGENTTUI and SRP_MCP
# name other programs to test, such as those of a package, or an engine that was built with sanitizers.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../.." && pwd); out=$repo/build/workbench
cores=$(nproc); cores=$((cores < 16 ? cores : 16))
export CIRCUIT_ENGINE=${CIRCUIT_ENGINE:-$repo/build/circuit-engine} CIRCUIT_GIT=${CIRCUIT_GIT:-$(command -v git)}
export CIRCUIT_AGENT=${CIRCUIT_AGENT:-$out/circuit-agent} AGENTTUI=${AGENTTUI:-$out/agenttui}
# (all that these programs are made of is in vendor/)
in_harness() { (cd "$here/agent/harness"; GOFLAGS=-mod=vendor GOTOOLCHAIN=local CGO_ENABLED=0 "$@"); }

build() {
  cmake -S "$repo" -B "$repo/build"; cmake --build "$repo/build" -j "$cores" --target circuit-engine
  mkdir -p "$out"; in_harness go build -trimpath -o "$out/" . agenttui/cmd/agenttui
}
# As build.sh makes it, but for the Python, which is the one of this computer
parser() {
  local to=$out/results; rm -rf "$to"; mkdir -p "$to"; python3.13 -m venv "$to/python"
  "$to/python/bin/pip" install --quiet --disable-pip-version-check --no-deps --only-binary :all: --require-hashes -r "$here/make/python.txt"
  cp -r "$repo/third_party/spice_result_parser/src/spice_result_parser" "$to/python/lib/python3.13/site-packages"
  install "$here/make/srp-mcp" "$to/srp-mcp"; "$to/python/bin/python3.13" -I "$here/make/parser-tools.py" > "$to/tools.json"
}
programs() {
  local odd; odd=$(cd "$here/agent/harness"; gofmt -l ./*.go)
  if [ -n "$odd" ]; then printf 'gofmt would write these another way:\n%s\n' "$odd" >&2; exit 1; fi
  in_harness go vet ./...; in_harness go test ./...
}
window() { (cd "$here/circuit"; node --test test/*.test.js); }
agent() {
  if [ -z "${SRP_MCP:-}" ] && [ -x "$out/results/srp-mcp" ]; then export SRP_MCP=$out/results/srp-mcp; fi
  (cd "$here/agent"; node --test test/*.test.js)
}

[ $# -gt 0 ] || set -- build programs window agent
for part; do
  case $part in build | parser | programs | window | agent) ;; *) echo "test.sh knows no part \"$part\". Its first lines list them." >&2; exit 2;; esac
done
for part; do printf '\n== %s\n' "$part"; "$part"; done
