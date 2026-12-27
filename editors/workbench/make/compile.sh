#!/bin/bash
# Compiles the C and C++ parts for glibc 2.17, with nothing but the compiler:
#
#     compile.sh engine  ZIG OUT             circuit-engine and netlist-lsp, from the sources of this repository
#     compile.sh modules ZIG NODE SOURCE     the native modules of the editor, each in its place in SOURCE/node_modules
#
# ZIG_GLOBAL_CACHE_DIR names the folder where the compiler keeps what it has compiled before.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../../.." && pwd)
cores=$(nproc); cores=$((cores < 16 ? cores : 16)) # (a compiler takes up to 450 MB)
what=$1; export zig=$2 ZIG_LOCAL_CACHE_DIR=$ZIG_GLOBAL_CACHE_DIR
target="-target x86_64-linux-gnu.2.17"
# waits for the jobs, and fails if one of them did
all() { local job bad=0; for job in $(jobs -p); do wait "$job" || bad=1; done; return $bad; }

if [ "$what" = engine ]; then
  export out=$3; version=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")
  export flags="$target -std=c++17 -O3 -DNDEBUG -DSPICE_VERSION=\"$version\" -Iinclude -Isrc"
  cd "$repo"; mapfile -t common < <(find src -name '*.cc' | sort); common=("${common[@]/%.cc/.o}")
  find src tools/netlist_lsp.cc editors/workbench/circuit/engine -name '*.cc' | sort | xargs -P "$cores" -I{} bash -c 'o=$out/${1%.cc}.o; mkdir -p "$(dirname "$o")"; "$zig" c++ $flags -c "$1" -o "$o"' - {}
  cd "$out"
  # zig 0.11.0 without zig.patch has a stat that does not say why it failed. Then a file that is missing seems to be there
  printf '#include <%s>\n' errno.h sys/stat.h > stat.c; echo 'int main(void) { struct stat s; errno = 0; return !(stat("/not/there", &s) && errno == ENOENT); }' >> stat.c
  "$zig" cc $target stat.c -o stat; ./stat || { echo "the compiler lacks make/zig.patch" >&2; exit 1; }
  "$zig" c++ $target -s -pthread tools/netlist_lsp.o "${common[@]}" -o netlist-lsp
  "$zig" c++ $target -s -pthread editors/workbench/circuit/engine/*.o "${common[@]}" -o circuit-engine
  exit
fi

node=$3 modules=$4/node_modules work=$ZIG_GLOBAL_CACHE_DIR/modules; mkdir -p "$work"
# native MODULE NAME SOURCES AND FLAGS: build/Release/NAME.node of the module, where its JavaScript looks for it
native() {
  local dir=$modules/$1 name=$2; shift 2; mkdir -p "$dir/build/Release"
  (cd "$dir"; "$zig" c++ $target -shared -fPIC -O3 -s -std=gnu++17 -fno-rtti -pthread -w -Wno-enum-constexpr-conversion -D_FILE_OFFSET_BITS=64 \
    -DBUILDING_NODE_EXTENSION -DNODE_GYP_MODULE_NAME="$name" -I"$node/include/node" "$@" -o "build/Release/$name.node")
  echo "  $name"
}
# the C++ interface of Node: the module's own copy, or else the common one
api() { local own=$modules/$1/node_modules/node-addon-api; [ -d "$own" ] && echo "-I$own" || echo "-I$modules/node-addon-api"; }

native @parcel/watcher watcher src/{binding,Watcher,Backend,DirTree,Glob,watchman/BSER,watchman/WatchmanBackend,shared/BruteForceBackend,linux/InotifyBackend,unix/legacy}.cc \
  -DNAPI_DISABLE_CPP_EXCEPTIONS -DWATCHMAN -DINOTIFY -DBRUTE_FORCE "$(api @parcel/watcher)" &
native @vscode/spdlog spdlog src/{main,logger}.cc -DNAPI_CPP_EXCEPTIONS -Ideps/spdlog/include "$(api @vscode/spdlog)" &
native @vscode/policy-watcher vscode-policy-watcher src/main.cc src/linux/PolicyWatcher.cc -DLINUX "$(api @vscode/policy-watcher)" &
native native-is-elevated iselevated src/iselevated.cc -fno-exceptions &
native native-watchdog watchdog src/watchdog.cc -fno-exceptions &
{ # the keyboard: linked with empty stand-ins for the two libraries of X11, which are only on the machine that runs the editor
  printf 'void %s(void) {}\n' XCloseDisplay XFlush XFreeModifiermap XGetModifierMapping XLookupString XNextEvent XOpenDisplay XPending \
    XkbGetState XkbKeycodeToKeysym XkbLibraryVersion XkbQueryExtension XkbSelectEvents > "$work/X11.c"
  echo 'void XkbRF_GetNamesProp(void) {}' > "$work/xkbfile.c"
  "$zig" cc $target -shared -s -Wl,-soname,libX11.so.6 "$work/X11.c" -o "$work/libX11.so"
  "$zig" cc $target -shared -s -Wl,-soname,libxkbfile.so.1 "$work/xkbfile.c" -o "$work/libxkbfile.so"
  native native-keymap keymapping src/{string_conversion,keymapping,keyboard_x}.cc deps/chromium/x/keysym_to_unicode.cc -fno-exceptions -I"$repo/third_party/workbench/x11" -L"$work" -lX11 -lxkbfile
} &
{ # the database of the settings
  sqlite=$modules/@vscode/sqlite3/deps/sqlite
  flags="-DSQLITE_THREADSAFE=1 -DHAVE_USLEEP=1 -DSQLITE_ENABLE_FTS3 -DSQLITE_ENABLE_FTS4 -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE -DSQLITE_ENABLE_DBSTAT_VTAB=1 -DSQLITE_ENABLE_MATH_FUNCTIONS -DNDEBUG"
  "$zig" cc $target -c -fPIC -O3 -std=c99 -D_REENTRANT=1 -D_FILE_OFFSET_BITS=64 $flags "$sqlite/sqlite3.c" -o "$work/sqlite3.o"
  native @vscode/sqlite3 vscode-sqlite3 src/{backup,database,node_sqlite3,statement}.cc "$work/sqlite3.o" $flags -DNAPI_DISABLE_CPP_EXCEPTIONS=1 -DNODE_API_SWALLOW_UNTHROWABLE_EXCEPTIONS -I"$sqlite" "$(api @vscode/sqlite3)"
} &
all
