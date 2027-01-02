// What can be a name of the circuit in a line of the terminal: names.js of the plugin knows which
// of them are in the netlist.
//
// `ldo.sp:67`, `XLDO.XAMP.MPD2`, `net<3>`, `vdd!`, and what stands alone can be the name of a cell:
// `[{ word, at, whole, isPlace }]`. `whole`: it is a part of the one with this number, and only
// counts if that is no name. `isPlace`: this part names a file, or a line of it, as grep writes it
// before what it has found there: `ldo.sp:67:R1 vout vfb 120k`
// (`ldo.sp:67:3` is a place as a whole)
const PLACE = /^[^:]+\.[a-z]\w*(?::\d+)?(?=:(?!\d+(?:[:-]\d+)?$))/i;
// (`Prüfung/tb.sp`; but where Chinese stands beside a name, that is no part of it)
const WORD = /[\w\p{Script=Latin}~./][\w\p{Script=Latin}.\-/~!<>:#$()[\]+*]*/gu;
function namesIn(text) {
  const out = [];
  const add = (word, at, whole, isPlace) =>
    word.length > 1 && /\p{Script=Latin}/u.test(word) && out.push({ word, at, whole, isPlace });
  for (const { 0: found, index } of text.matchAll(WORD)) {
    let word = found.replace(/[.:,]+$/, "");
    // (`v(out)` is a name, and `out)` the end of a remark)
    if (!word.includes("(")) word = word.replace(/\).*$/, "");
    add(word, index);
    const whole = out.length - 1;
    const [place] = PLACE.exec(word) || [""];
    const end = index + place.length;
    if (place) add(place, index, whole, true);
    if (/[/:+-]/.test(word)) {
      for (const part of word.slice(place.length).matchAll(/[^/:+-]+/g)) {
        add(part[0], end + part.index, whole);
      }
    } // (`mm1/mm0`)
  }
  return out;
}
if (typeof module !== "undefined") module.exports = { namesIn };
