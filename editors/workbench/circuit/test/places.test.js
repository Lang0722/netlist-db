// Where a line of a text is in the circuit: the plugin finds its cell and its element in the text
// (../text.js), and the engine the level that has them (src/view/navigator.h, `cell`). So both have
// to see the same in it. It needs the engine:
//   CIRCUIT_ENGINE=…/circuit-engine node --test
const assert = require("node:assert/strict");
const { cellAt, elementAt } = require("../text");
const { it, asker } = require("./asker");

// Cells and elements as people and tools write them
const TEXT = `* the title
* a comment of the library
* Library name: lib
* Cell name: inv

.subckt inv in out vdd vss
+ w=1u
m1 out in vss vss nch
+ w='w'
* in between
+ l=30n

$ another
+ m=2
\tM2 out in vdd vdd nch w=2u l=30n $ behind
.ends inv
* between

  .SUBCKT buf a y vdd vss
  xi1 a n vdd vss inv w=2u
.subckt inner p q
r1 p q 1k
r2 p \\
  q \\
  2k
c1 p q
+ 1p \\
 m=2
.ends
xi2 n y vdd vss inv
  + w=3u
xi3 a y inner
.ENDS buf
.macro mac a b
r1 a b 1
.eom
.param x=1
+ y=2
v1 vdd 0 1.8
xb a y vdd 0 buf
xm a y mac
+
.model nch nmos level=1
.if (x==1)
r9 a 0 1k // a comment of another tool
.else
r8 a 0 1k
.endif
.subckt
+ later a b
r7 a b 7
.ends
xl a y later
.include 'more.sp'
.end
`;
const MORE = "r10 b 0 1k\n.subckt other a\nc1 a 0 1p\n.ends\nxo b other";

for (const [how, end] of [
  ["", "\n"],
  [", with the line ends of Windows", "\r\n"],
]) {
  it(`the engine finds what the text has on a line${how}`, async (t) => {
    const files = Object.fromEntries(
      Object.entries({ "text.sp": TEXT, "more.sp": MORE }).map(([name, text]) => [
        name,
        text.replace(/\n/g, end),
      ]),
    );
    const ask = await asker(t, files);
    const seen = new Set();
    const LEVELS = {
      inv: "xb.xi1",
      buf: "xb",
      inner: "xb.xi3",
      mac: "xm",
      later: "xl",
      other: "xo",
    };
    for (const [name, text] of Object.entries(files)) {
      const lines = text.split(/\r?\n/);
      const document = { lineCount: lines.length, lineAt: (k) => ({ text: lines[k] }) };
      for (let k = 0; k < lines.length; k++) {
        const cell = cellAt(document, k);
        const element = elementAt(document, k);
        const at = `line ${k + 1} of ${name}: ${lines[k]}`;
        if (cell) {
          const found = await ask("cell", cell.name, ask.file(name), cell.line, "");
          const { elements } = await ask("children", found.path);
          assert.deepEqual(
            [found.path, found.line, found.file],
            [LEVELS[cell.name], cell.line + (cell.name === "later"), ask.file(name)],
            at,
          ); // (the engine has the line of the name)
          if (element) {
            assert.equal(
              (elements.find((one) => one.name === element.name) || {}).line,
              element.line,
              at,
            );
          }
        } else if (element) {
          const found = await ask("cell", "", ask.file(name), element.line, "");
          assert.deepEqual(
            [found.path, found.element, found.error],
            element.name === "r8"
              ? [undefined, undefined, "no element starts in this line"]
              : ["", element.name, undefined],
            at,
          );
        }
        if (element) seen.add(element.name);
      }
    }
    assert.deepEqual(
      [...seen],
      [
        "m1",
        "M2",
        "xi1",
        "r1",
        "r2",
        "c1",
        "xi2",
        "xi3",
        "v1",
        "xb",
        "xm",
        "r9",
        "r8",
        "r7",
        "xl",
        "r10",
        "xo",
      ],
    );
  });
}

it("cells of the same name are told apart by their place, also after lines were added above them", async (t) => {
  const text =
    "* two cells have one of their own\n.subckt a x\n.subckt own y\nr1 y 0 1\n.ends\nx1 x own\n.ends\n.subckt b x\n.subckt own y\nr2 y 0 1\n.ends\nx1 x own\n.ends\nxa n a\nxb n b\n.end\n";
  const ask = await asker(t, { "two.sp": text });
  const find = async (name, line, here = "") =>
    (await ask("cell", name, ask.file("two.sp"), line, here)).path;
  assert.deepEqual(
    [
      await find("own", 3),
      await find("own", 9),
      await find("own", 11),
      await find("OWN", 4),
      await find("b>own", 3),
    ],
    ["xa.x1", "xb.x1", "xb.x1", "xa.x1", "xb.x1"],
  );
});

it("an element of a text with edits that are not saved is found by its name", async (t) => {
  const ask = await asker(t, {
    "top.sp":
      "* a cell with its elements in another file\n.subckt amp in out\n.include 'parts.sp'\n.ends\nx1 a b amp\nr1 a 0 1k\nr2 b 0 1k\n.subckt load a\nr1 a 0 5k\nr5 a 0 5k\n.ends\nx2 b load\n.end\n",
    "parts.sp": "r1 in out 1k\nr2 in 0 2k\n.subckt own a\nr1 a 0 3k\nr4 a 0 3k\n.ends\nx3 in own\n",
  });
  const find = async (file, line, name) => {
    const { path: at, element, error } = await ask("cell", "", ask.file(file), line, "", name);
    return error || [at, element];
  };
  // it is in the cell that includes the file, or at the top level, wherever its line is now
  assert.deepEqual(
    [
      await find("parts.sp", 30, "R1"),
      await find("parts.sp", 1, "x3"),
      await find("top.sp", 1, "r1"),
      await find("top.sp", 9, "R2"),
    ],
    [
      ["x1", "r1"],
      ["x1", "x3"],
      ["", "r1"],
      ["", "r2"],
    ],
  );
  // in a cell of this file it would be known by the cell; and one that is new is nowhere
  assert.deepEqual(
    [
      await find("parts.sp", 5, "r4"),
      await find("top.sp", 10, "r5"),
      await find("top.sp", 6, "r77"),
    ],
    Array(3).fill("no element starts in this line"),
  );
});
