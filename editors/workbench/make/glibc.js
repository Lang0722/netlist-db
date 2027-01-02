// Fails when a program or a library below a folder asks for more than CentOS 7 has: glibc 2.17, and
// the C++ library of GCC 4.8.
//
//     node glibc.js FOLDER...
"use strict";
const fs = require("fs");
const path = require("path");
const limits = { GLIBC: "2.17", GLIBCXX: "3.4.19", CXXABI: "1.3.7" };
const compare = (a, b) => a.localeCompare(b, "en", { numeric: true });

/** The versions that an ELF file asks its libraries for: its section of the type "needed versions". */
function needed(file) {
  const b = fs.readFileSync(file);
  const found = [];
  if (b.length < 64 || b.toString("latin1", 0, 4) !== "\x7fELF") return undefined;
  const word = (at) => b.readUInt32LE(at);
  const long = (at) => Number(b.readBigUInt64LE(at));
  const text = (at) => b.toString("latin1", at, b.indexOf(0, at));
  const section = (n) => long(0x28) + n * b.readUInt16LE(0x3a);
  for (let n = 0; n < b.readUInt16LE(0x3c); n++) {
    if (word(section(n) + 4) !== 0x6ffffffe) continue;
    const names = long(section(word(section(n) + 40)) + 24);
    for (let library = long(section(n) + 24), next = 1; next; library += next) {
      next = word(library + 12);
      for (let version = library + word(library + 8), more = 1; more; version += more) {
        more = word(version + 12);
        found.push(text(names + word(version + 8)));
      }
    }
  }
  return found;
}

let programs = 0;
let bad = 0;
for (const top of process.argv.slice(2)) {
  (function walk(dir) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      const file = path.join(dir, entry.name);
      if (entry.isDirectory()) {
        walk(file);
        continue;
      }
      const versions = entry.isFile() ? needed(file) : undefined;
      if (!versions) continue;
      const newest = {};
      for (const [, name, version] of versions
        .map((v) => /^(\w+?)_([\d.]+)$/.exec(v))
        .filter(Boolean)) {
        if (name in limits && !(compare(newest[name] ?? "", version) > 0)) newest[name] = version;
      }
      const over = Object.keys(newest).some((name) => compare(newest[name], limits[name]) > 0);
      console.log(
        over ? "BAD" : "ok ",
        path.relative(top, file),
        Object.entries(newest)
          .map((pair) => pair.join("_"))
          .join(" "),
      );
      programs++;
      bad += over;
    }
  })(top);
}
console.log(`${programs} programs and libraries, ${bad} too new for CentOS 7`);
process.exit(bad || !programs ? 1 : 0);
