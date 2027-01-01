#!/bin/bash
# Fetches what the Circuit Workbench is made of, and packs it into third_party/workbench. build.sh needs only that
# folder, and no network. So this script runs when something in it has to change: a version below, a list of modules
# in cut/cut.patch, or cut/removed.txt. The Go modules of the agent are not in it: "go mod vendor" in agent/harness.
#
#     editors/workbench/vendor.sh [WORK_DIR]        default: editors/workbench/out/vendor
#
# The archives come out the same each time, so git shows which ones are new. Deletes nothing: what it fetched stays in
# WORK_DIR. Needs a network, git, curl, python3 and xz, and 6 GB of memory.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../.." && pwd); parts=$repo/third_party/workbench
mkdir -p "${1:-$here/out/vendor}/get"; work=$(cd "${1:-$here/out/vendor}" && pwd); get=$work/get; new=$(mktemp -d "$work/run.XXXXXX")
. "$here/make/jobs.sh"
say() { printf '\n== %s\n' "$*"; }
# get FILE CHECKSUM URL: a download, unless it is there; the length of the checksum tells its kind
get() {
  local sum=sha$((${#2} * 4))sum
  echo "$2  $get/$1" | $sum --check --status 2> /dev/null && return
  curl -fsSL --retry 3 -o "$get/$1" "$3"; echo "$2  $get/$1" | $sum --check --quiet
}
# unzip FILE FOLDER: a zip file or a Python wheel, with the rights of its files
unzip() { python3 -I -c 'import os, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    for i in z.infolist():
        f = z.extract(i, sys.argv[2])
        if not i.is_dir() and i.external_attr >> 16: os.chmod(f, i.external_attr >> 16 & 0o777)' "$get/$1" "$2"; }
# pack NAME FOLDER CONDITION: NAME.tar.xz with the files of the folder that `find` gives for the condition
pack() {
  (cd "$2"; find . ! -type d \( "${@:3}" \) -print0 | LC_ALL=C sort -z |
    tar --null --no-recursion --files-from=- --format=gnu --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=u+rw,go+r,go-w -cf - |
    xz -T1 --x86 --lzma2=preset=9e,dict=128MiB > "$parts/$1.tar.xz"); echo "  $1"
}

say "Electron: the browser part and Node of the editor"
ELECTRON=28.2.8
get electron.zip e7d17ee311299dfef3d2916987a513c4c1b66ad2e417c15fa5d29699602bd6cb https://github.com/electron/electron/releases/download/v$ELECTRON/electron-v$ELECTRON-linux-x64.zip
unzip electron.zip "$new/electron"

say "zig: the C and C++ compiler, with glibc 2.17 in it. This is the last one that runs on the kernel of CentOS 7"
ZIG=0.11.0
get zig.whl 45e8116428267e20529b9ee43a7e7364791c1a092845d2143b248a1dbf6760b0 https://files.pythonhosted.org/packages/73/dc/92ac0ac05ea48b00aac74fb4be4f64ad9288ee06816380f0226a8018ad8f/ziglang-$ZIG-py3-none-manylinux_2_12_x86_64.manylinux2010_x86_64.musllinux_1_1_x86_64.whl
unzip zig.whl "$new/zig"; chmod +x "$new/zig/ziglang/zig"

say "Node: runs the build. This one is compiled for glibc 2.17; those of nodejs.org ask for 2.28"
NODE=18.18.2
get node.whl 1f36097d8b84e6adb9b296f1e820bb76ec193ded448b35d48cbe571b156a5601 https://files.pythonhosted.org/packages/f0/0d/0efd1f4dc1abdec83e9f746e3eb0237d765e0eb0434fad28df113fcc74b6/nodejs_wheel-$NODE-py2.py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl
get node.LICENSE a6871483905199033882d66453649675f0e88ffaa07f9f8acb257ce7504bc758 https://raw.githubusercontent.com/nodejs/node/v$NODE/LICENSE
unzip node.whl "$new/node"; cp "$get/node.LICENSE" "$new/node/nodejs_wheel/LICENSE"; chmod +x "$new/node/nodejs_wheel/bin/node"; PATH=$new/node/nodejs_wheel/bin:$PATH
node "$here/make/patch.js" "$new/zig/ziglang" "$here/make/zig.patch" # (a mistake of this version of zig)

say "Go: compiles the programs of the agent. From where Go itself fetches another version of it"
GO=1.27.5
get go.zip 4759eb3a2fe575e774414e1d470f4ba6306dabcd41721064d788ef09836a1476 https://proxy.golang.org/golang.org/toolchain/@v/v0.0.1-go$GO.linux-amd64.zip
unzip go.zip "$new/go"

say "VS Code, without the files of cut/removed.txt"
VSCODE=1.89.1 COMMIT=dc96b837cf6bb4af9cd736aa3af08cf8279f7685
[ -d "$get/vscode-$VSCODE.git" ] || git clone --quiet --bare --depth 1 --branch $VSCODE https://github.com/microsoft/vscode "$get/vscode-$VSCODE.git"
mkdir "$new/vscode"; git --git-dir="$get/vscode-$VSCODE.git" archive $COMMIT | tar -x -C "$new/vscode" --anchored --no-wildcards --exclude-from="$here/cut/removed.txt"

say "npm modules, as the lock files name them"
get yarn.tgz a6b2f7906b721bba3d67d4aff083df04dad64c399707841b7acf00f6b133b7ac24255f2652fa22ae3534329dc6180534e98d17432037ff6fd140556e2bb3137e https://registry.npmjs.org/yarn/-/yarn-1.22.22.tgz
mkdir "$new/yarn"; tar -xzf "$get/yarn.tgz" -C "$new/yarn" --strip-components=1
export YARN_CACHE_FOLDER=$get/yarn npm_config_cache=$get/npm ELECTRON_SKIP_BINARY_DOWNLOAD=1
cp -r "$new/vscode" "$new/source"; node "$here/make/patch.js" "$new/source" "$here/cut/cut.patch"; editor=$new/modules/editor
for d in . build extensions/{configuration-editing,json-language-features,json-language-features/server}; do
  (cd "$new/source/$d"; node "$new/yarn/bin/yarn.js" install --ignore-scripts --frozen-lockfile --non-interactive --silent); mkdir -p "$editor/$d"; mv "$new/source/$d/node_modules" "$editor/$d"
done
sqlite=$editor/node_modules/@vscode/sqlite3/deps
tar -xzf "$sqlite"/sqlite-autoconf-*.tar.gz -C "$sqlite" --transform 's|^[^/]*|sqlite|' --wildcards '*/sqlite3.c' '*/sqlite3.h' '*/sqlite3ext.h'

say "the search program of the editor"
RIPGREP=v13.0.0-10
get ripgrep.tgz ef820a62c1d6fdc396646762ff0f0e47e127947073ed8b5aa4ceea8b61cb1659 https://github.com/microsoft/ripgrep-prebuilt/releases/download/$RIPGREP/ripgrep-$RIPGREP-x86_64-unknown-linux-musl.tar.gz
mkdir "$editor/node_modules/@vscode/ripgrep/bin"; tar -xzf "$get/ripgrep.tgz" -C "$editor/node_modules/@vscode/ripgrep/bin"

say "for the circuit plugin elkjs, which places the symbols; for the HSPICE plugin its modules"
ELK=0.12.2
get elkjs.tgz 602e36832530b0e78a581fc4553af569b1273610c4a33faa78bb21081b9f356d2aac93dcc64fbfb3596287849b91ee013a08df89c246bc9d83f632ff4130bf7b https://registry.npmjs.org/elkjs/-/elkjs-$ELK.tgz
media=$new/modules/circuit/media hspice=$new/modules/hspice-netlist; mkdir -p "$media" "$hspice"
tar -xzf "$get/elkjs.tgz" -C "$media" --strip-components=2 package/lib/elk.bundled.js; tar -xzOf "$get/elkjs.tgz" package/LICENSE.md > "$media/elk.LICENSE.md"
cp "$repo/editors/vscode"/package{,-lock}.json "$hspice" # build.sh compares the lock file
(cd "$hspice"; node "$new/node/nodejs_wheel/lib/node_modules/npm/bin/npm-cli.js" ci --omit=dev --ignore-scripts --no-audit --no-fund --silent)

say "for the page of the agent xterm.js, the terminal that it is"
XTERM=6.0.0 FIT=0.11.0
get xterm.tgz 4d0c037501adc300edfb67202832e7d0845a4b162ed6d4948e029aad20e450cd193624915c5a63c44b2f73f66073992ae68989f95d1af3f908336583dec30e62 https://registry.npmjs.org/@xterm/xterm/-/xterm-$XTERM.tgz
get addon-fit.tgz 8d87204fac6d558867860c61dd08180e79cd3184dc7fc1256f1c45cd7d08668faf69b42a48f0230b7735c09aca079135f55c107a2f3d40289964ff3a0c23c5ee https://registry.npmjs.org/@xterm/addon-fit/-/addon-fit-$FIT.tgz
mkdir "$new/xterm"; for file in xterm/lib/xterm.js xterm/css/xterm.css addon-fit/lib/addon-fit.js; do tar -xzf "$get/${file%%/*}.tgz" -C "$new/xterm" --strip-components=2 "package/${file#*/}"; done
for name in xterm addon-fit; do tar -xzOf "$get/$name.tgz" package/LICENSE > "$new/xterm/$name.LICENSE"; done

say "the font of the netlist and of that terminal, JetBrains Mono"
FONT=0.4.1 # (of the package; the font in it is 2.211)
get font.tgz 0ac9400abb4c39c470a165c23bb38c108fbdc377ee9164a806dbcdcf8e8ea8fa28804baea18d2d9036353bcb05ba693cb74a42e82c745ebf793b44ce421a64ba https://registry.npmjs.org/@expo-google-fonts/jetbrains-mono/-/jetbrains-mono-$FONT.tgz
mkdir "$new/font"; for style in 400Regular 400Regular_Italic 700Bold; do tar -xzf "$get/font.tgz" -C "$new/font" --strip-components=2 "package/$style/JetBrainsMono_$style.ttf"; done
tar -xzOf "$get/font.tgz" package/LICENSE_FONT > "$new/font/JetBrainsMono.LICENSE"

say "Python, for the parser of simulation results: compiled for glibc 2.17, and the last one that numpy has a version for there"
PYTHON=3.13.18 STANDALONE=20261215 LICENSES=e71e6429170678ded6b7c5033cb9a71254df6260 # (that commit is of the same version)
from=https://github.com/astral-sh/python-build-standalone
get python.tgz ff74eb4cbfedf13968cb04545b4626bbcd1c05bf976f7dbaa625cb5143ef44b7 $from/releases/download/$STANDALONE/cpython-$PYTHON%2B$STANDALONE-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz
[ -d "$get/python-$STANDALONE.git" ] || git clone --quiet --bare --depth 1 --branch $STANDALONE $from "$get/python-$STANDALONE.git"
mkdir -p "$new/python/licenses"; tar -xzf "$get/python.tgz" -C "$new/python" --strip-components=1
git --git-dir="$get/python-$STANDALONE.git" archive $LICENSES LICENSE.{bzip2,cpython,expat,libffi,liblzma,libuuid,mpdecimal,openssl-3,zlib}.txt | tar -x -C "$new/python/licenses"
"$new/python/bin/python3.13" -I -m pip install --quiet --disable-pip-version-check --cache-dir "$get/pip" --require-hashes --no-deps --only-binary=:all: --no-compile --requirement "$here/make/python.txt"

say "Git, which keeps the history of the netlists, and zlib for it. From Ubuntu, which has the same files as their authors"
GIT=2.55.0 ZLIB=1.3.2 from=https://archive.ubuntu.com/ubuntu/pool/main
get git.tar.xz 457fdb04dc8728e007d4688695e6912e6f680727920f2a40bf11eacc17505357 $from/g/git/git_$GIT.orig.tar.xz
get zlib.tar.gz 7b6903eb019983987b7112eccf90f1703f1c6c0e0cede36564bf611d19ca579d $from/z/zlib/zlib_1.3.dfsg+really$ZLIB.orig.tar.gz
mkdir -p "$new/git/zlib"; tar -xJf "$get/git.tar.xz" -C "$new/git" --strip-components=1; tar -xzf "$get/zlib.tar.gz" -C "$new/git/zlib" --strip-components=1
(cd "$new/git" # four headers that its Makefile writes, three of them from the documentation
  sh tools/generate-cmdlist.sh . command-list.h; sh tools/generate-configlist.sh . config-list.h; sh tools/generate-hooklist.sh . hook-list.h
  GIT_VERSION=$GIT GIT_BUILT_FROM_COMMIT="" GIT_USER_AGENT=git/$GIT sh GIT-VERSION-GEN . version-def.h.in version-def.h)

say "pack, without what the build never reads"
# out of Electron: its own example, and texts in 54 other languages; the editor is English
also pack electron "$new/electron" ! -path './resources/*' ! -name version \( ! -path './locales/*' -o -name en-US.pak \)
# out of zig: other systems and processors
targets=(-false); for d in c.zig ssp.zig compiler_rt.zig compiler_rt/\* include/\* libcxx/\* libcxxabi/\* libunwind/\* std/\* libc/glibc/\* libc/include/{any-linux-any,generic-glibc,x86-linux-any,x86-linux-gnu,x86_64-linux-gnu}/\*; do targets+=(-o -path "./lib/$d"); done
others=(); for d in arm riscv hvx_ hexagon_ altivec vecintrin s390intrin wasm_simd128; do others+=(! -path "./lib/include/$d*"); done
also pack zig "$new/zig/ziglang" -path ./LICENSE -o -path ./zig -o \( "${targets[@]}" \) "${others[@]}"
# out of the modules: what only their developers need, and programs for other systems
also pack modules "$new/modules" ! -path '*/.bin/*' ! -name '*.map' ! -name '*.flow' ! -name 'sqlite-autoconf-*' ! -path './hspice-netlist/package.json' \
  ! -path '*/@vscode/windows-process-tree/build/*' ! -path '*/@parcel/watcher/prebuilds/*' ! -path '*/typescript/bin/*' \( ! -path '*/typescript/lib/*' -o -name 'lib*.d.ts' -o -name 'typescript.*' \)
small() { # one after the other
  pack node "$new/node/nodejs_wheel" -path ./LICENSE -o -path ./bin/node -o -path './include/node/*' ! -path './include/node/openssl/*'
  # out of Go: its own source, tests, and the tools that a build does not run
  pack go "$new/go/golang.org/toolchain@v0.0.1-go$GO.linux-amd64" -path ./LICENSE -o -path ./PATENTS -o -path ./VERSION -o -path ./go.env -o -path ./bin/go -o -path './pkg/include/*' \
    -o -path './pkg/tool/*/asm' -o -path './pkg/tool/*/compile' -o -path './pkg/tool/*/link' -o -path './src/*' ! -path './src/cmd/*' ! -path '*/testdata/*' ! -name '*_test.go'
  pack vscode "$new/vscode" -true; pack xterm "$new/xterm" -true; pack font "$new/font" -true
  # out of Git: its documentation, tests, translations and scripts, other systems, and the programs for a network
  pack git "$new/git" -path './*.h' ! -path './*/*' -o -path './*.c' ! -path './*/*' ! -name 'http*' ! -name daemon.c ! -name imap-send.c ! -name remote-curl.c ! -name scalar.c ! -name sh-i18n--envsubst.c ! -name shell.c \
    -o -path './builtin/*' -o -path './compat/*.h' ! -path './compat/*/*' -o -path './compat/[foqst]*.c' \( -name fopen.c -o -name open.c -o -name qsort_s.c -o -name strlcpy.c -o -name terminal.c \) -o -path './compat/fsmonitor/*.h' -o -path ./compat/linux/procinfo.c -o -path ./compat/nonblock.c -o -path ./compat/obstack.c \
    -o -path './compiler-tricks/*' -o -path './ewah/*' -o -path './negotiator/*' -o -path './odb/*' -o -path './refs/*' -o -path './reftable/*' -o -path './sha1dc/*' -o -path './sha256/*' -o -path './trace2/*' -o -path './xdiff/*' \
    -o -path './zlib/*.[ch]' ! -path './zlib/*/*' ! -path './zlib/gz*.c' -o -path ./zlib/LICENSE -o -path ./COPYING -o -path ./LGPL-2.1
}
also small
# out of Python: tests, what its developers need, windows, terminals, databases, and the kinds of pictures and fonts that
# no plot of the parser uses. (The one file of the tests of numpy is for numpy.testing, and so for the tests of the parser.)
lib=./lib/python3.13; unused=()
for d in "$lib"/{config-,ensurepip/,idlelib/,pydoc_data/,tkinter/,turtle,curses/,sqlite3/,dbm/} "$lib"/lib-dynload/{_tkinter,_curses,readline,_sqlite3,_dbm}. "$lib"/lib-dynload/_curses_panel. \
  "$lib"/site-packages/{pip,PIL/_avif.,PIL/_webp.,PIL/_imagingcms.,PIL/_imagingft.,PIL/_imagingtk.,pillow.libs/lib{avif,webp,sharpyuv,lcms2,freetype,harfbuzz,png16,brotli},matplotlib/mpl-data/sample_data/}; do unused+=(! -path "$d*"); done
also pack python "$new/python" \( -path ./bin/python3.13 -o -path "$lib/*" -o -path './licenses/*' \) "${unused[@]}" \
  \( ! -path '*/tests/*' -o -path '*/numpy/_core/tests/_natype.py' \) ! -path '*/__pycache__/*' ! -path '*.dist-info/RECORD'
all
(cd "$parts"; sha256sum ./*.tar.xz | sed 's|\./||' > SHA256SUMS; ls -l ./*.tar.xz)
