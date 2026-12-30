// What can be a name of the circuit in a line of the terminal: names.js of the plugin knows which of them are in the netlist.
//
// `ldo.sp:67`, `XLDO.XAMP.MPD2`, `net<3>`, `vdd!`, and what stands alone can be the name of a cell: `[{ word, at, whole }]`.
// `whole`: it is a part of the one with this number, and only counts if that is no name
const WORD = /[\w\p{Script=Latin}~./][\w\p{Script=Latin}.\-/~!<>:#$()[\]+*]*/gu; // (`Prüfung/tb.sp`; but where Chinese stands beside a name, that is no part of it)
function namesIn(text) {
  const out = [], add = (word, at, whole) => word.length > 1 && /\p{Script=Latin}/u.test(word) && out.push({ word, at, whole });
  for (const { 0: found, index } of text.matchAll(WORD)) {
    let word = found.replace(/[.:,]+$/, "");
    if (!word.includes("(")) word = word.replace(/\).*$/, ""); // (`v(out)` is a name, and `out)` the end of a remark)
    add(word, index);
    const whole = out.length - 1;
    if (/[/:+-]/.test(word)) for (const part of word.matchAll(/[^/:+-]+/g)) add(part[0], index + part.index, whole); // (`mm1/mm0`)
  }
  return out;
}
if (typeof module !== "undefined") module.exports = { namesIn };
