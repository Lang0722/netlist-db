// What a page that begins anew gets of the terminal (screen.js).
const test = require("node:test");
const assert = require("node:assert/strict");
const { screenOf } = require("../screen");

const CLEAR = "\x1b[3J";
function start() {
  const told = [];
  const screen = screenOf({ tell: (type, more) => told.push([type, more && more.text]) });
  return {
    screen,
    told,
    again() {
      screen.again();
      return told.pop()[1];
    },
  };
}

test("a page that begins anew gets what the terminal shows", () => {
  const { screen, told, again } = start();
  for (const piece of ["one\n", "two\n"]) screen.out(piece);
  assert.deepEqual(
    [told, again()],
    [
      [
        ["out", "one\n"],
        ["out", "two\n"],
      ],
      "one\ntwo\n",
    ],
  );
  screen.out(`three${CLEAR}four${CLEAR}five`);
  assert.equal(again(), `${CLEAR}five`);
  // (as a program writes it, in pieces)
  for (const piece of ["six\x1b[", "3", "J", "seven"]) screen.out(piece);
  assert.equal(again(), `${CLEAR}seven`);
  screen.clear(); // another conversation
  for (const piece of ["\x1b", "[3", "eight"]) screen.out(piece);
  assert.equal(again(), "\x1b[3eight");
});

test("of a long conversation the end is kept, and each piece costs the same", () => {
  const { screen, again } = start();
  const line = `${"x".repeat(99)}\n`;
  const began = Date.now();
  screen.out("the beginning\n");
  screen.out(line.repeat(45000));
  for (let k = 0; k < 20000; k++) screen.out(line);
  const kept = again();
  assert.ok(
    kept.length >= 4 * 2 ** 20 - 100 &&
      kept.length <= 5 * 2 ** 20 &&
      kept.startsWith("x") &&
      kept.endsWith(line),
    `${kept.length} letters`,
  );
  assert.equal(kept.length % line.length, 0); // (it begins with a whole line)
  assert.ok(Date.now() - began < 5000, `${Date.now() - began} ms`);
});
