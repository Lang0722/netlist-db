"""glibc.py DIR...: fails if a program or library below DIR asks for more than CentOS 7 has (glibc 2.17, libstdc++ 3.4.19)."""
import os, re, subprocess, sys

LIMITS = {"GLIBC": (2, 17), "GLIBCXX": (3, 4, 19), "CXXABI": (1, 3, 7)}
found, bad = 0, 0
for top in sys.argv[1:]:
    for folder, _, names in os.walk(top):
        for path in (os.path.join(folder, n) for n in names):
            if os.path.islink(path) or open(path, "rb").read(4) != b"\x7fELF": continue
            found += 1; newest, over = {}, []
            for line in subprocess.run(["objdump", "-T", path], capture_output=True, text=True).stdout.splitlines():
                m = re.search(r"\*UND\*.*?\b(GLIBC|GLIBCXX|CXXABI)_([0-9.]+)\)?\s+(\S+)", line)
                if not m: continue
                version = tuple(map(int, m[2].split("."))); newest[m[1]] = max(newest.get(m[1], (0,)), version)
                if version > LIMITS[m[1]]: over.append(m[3] + "@" + m[2])
            print("BAD" if over else "ok ", os.path.relpath(path, top), " ".join(k + "_" + ".".join(map(str, v)) for k, v in newest.items()), *over[:8]); bad += bool(over)
print(f"{found} programs and libraries, {bad} too new for CentOS 7")
sys.exit(bad > 0 or not found)
