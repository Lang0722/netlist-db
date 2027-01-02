// A small SKILL for the tests: it runs virtuoso.il where there is no Virtuoso. It is strict: a
// function that it does not know, a wrong number of arguments, a wrong type, a variable without a
// value are errors here, as they are there.
//
// `nil` and the empty list are null, `t` is true, a list is an array, a whole number is a number of
// JavaScript, and a number with a point is a Real: 3 / 2 is 1, and 3 / 2.0 is 1.5. Lists are never
// changed in place.

class Sym {
  constructor(name) {
    this.name = name;
  }
}
class Real {
  constructor(value) {
    this.value = value;
  }
}
class Key {
  constructor(name) {
    this.name = name;
  }
} // (?name before an argument)
class Table {
  constructor(name, none) {
    Object.assign(this, { name, none, all: new Map() });
  }
}
// Something that has an identity: a window, an instance, a net. `facts` is what can be asked with
// ~>
class Thing {
  constructor(kind, facts, set = {}) {
    Object.assign(this, { kind, facts, set, id: ++Thing.count, isGone: false });
  }
}
Thing.count = 0x1a2b3c00;

const names = new Map();
const sym = (name) => names.get(name) || (names.set(name, new Sym(name)), names.get(name));
class SkillError extends Error {
  constructor(who, text, ...more) {
    super(`${who}: ${text}${more.map((one) => ` ${print(one)}`).join("")}`);
    this.kept = [who, 0, true, null, [`*Error* ${who}: ${text}`, ...more]];
  }
}

const isNumber = (value) => typeof value === "number" || value instanceof Real;
const amount = (value) => (value instanceof Real ? value.value : value);
const real = (value) => new Real(value);
const isList = (value) => value === null || Array.isArray(value);
const list = (all) => (all && all.length ? all : null);
const items = (value) => value || [];

// As %L prints it. (A number with a point has 7 digits then, so more of it is lost)
function print(value) {
  if (value === null || value === undefined) return "nil";
  if (value === true) return "t";
  if (value instanceof Real) {
    const text = String(Number(value.value.toPrecision(7)));
    return /[.e]/.test(text) ? text : `${text}.0`;
  }
  if (typeof value === "number") return String(value);
  if (typeof value === "string") {
    return `"${value.replace(/[\\"]/g, "\\$&").replace(/\n/g, "\\n").replace(/\t/g, "\\t")}"`;
  }
  if (Array.isArray(value)) return `(${value.map(print).join(" ")})`;
  if (value instanceof Sym) return value.name;
  if (value instanceof Key) return `?${value.name}`;
  if (value instanceof Table) return `table:${value.name}`;
  if (value instanceof Thing) return `${value.kind}:0x${value.id.toString(16)}`;
  return "funobj";
}
function isEqual(a, b) {
  if (a === b) return true;
  if (isNumber(a) && isNumber(b)) return amount(a) === amount(b);
  return (
    Array.isArray(a) &&
    Array.isArray(b) &&
    a.length === b.length &&
    a.every((one, k) => isEqual(one, b[k]))
  );
}

// ------------------------------------------------------------------------- the text

const TOKEN =
  /\s+|;[^\n]*|"(?:[^"\\]|\\[^])*"|\d+\.\d*(?:e[+-]?\d+)?|\d+(?:e[+-]?\d+)|\d+|\?[A-Za-z_]\w*|[A-Za-z_]\w*|~>|->|==|!=|<=|>=|&&|\|\||[-+*/<>=!'()[\].]/gy;
function tokens(text) {
  const all = [];
  let line = 1;
  let isApart = true;
  TOKEN.lastIndex = 0;
  while (TOKEN.lastIndex < text.length) {
    const at = TOKEN.lastIndex;
    const [part] = TOKEN.exec(text) || [];
    if (part === undefined) {
      throw new SkillError("lineread", `syntax error at line ${line}: ${text.slice(at, at + 20)}`);
    }
    if (/^[\s;]/.test(part)) isApart = true;
    else {
      all.push({ part, line, isApart });
      isApart = false;
    }
    line += (part.match(/\n/g) || []).length;
  }
  return all;
}
const LEVEL = {
  "=": [1, "setq"],
  "||": [2, "or"],
  "&&": [3, "and"],
  "==": [4, "equal"],
  "!=": [4, "nequal"],
  "<": [5, "lessp"],
  "<=": [5, "leqp"],
  ">": [5, "greaterp"],
  ">=": [5, "geqp"],
  "+": [6, "plus"],
  "-": [6, "difference"],
  "*": [7, "times"],
  "/": [7, "quotient"],
};
// All forms of a text, as lists
function parse(text) {
  const all = tokens(text);
  const forms = [];
  let k = 0;
  const fail = (what) => {
    throw new SkillError(
      "lineread",
      `syntax error at line ${(all[Math.min(k, all.length - 1)] || { line: 0 }).line}: ${what}`,
    );
  };
  const is = (part) => k < all.length && all[k].part === part;
  const take = (part) => {
    if (!is(part)) fail(`${part} expected`);
    k++;
  };
  const word = (part) => (part === "nil" ? null : part === "t" ? true : sym(part));
  const upTo = (end, one) => {
    const found = [];
    while (!is(end)) {
      if (k >= all.length) fail(`${end} expected`);
      found.push(one());
    }
    k++;
    return found;
  };
  const plain = ({ part }) =>
    part[0] === '"'
      ? part.slice(1, -1).replace(/\\([^])/g, (_, c) => ({ n: "\n", t: "\t" })[c] || c)
      : /^\d+$/.test(part)
        ? Number(part)
        : /^\d/.test(part)
          ? real(Number(part))
          : part[0] === "?"
            ? new Key(part.slice(1))
            : /^\w/.test(part)
              ? word(part)
              : undefined;
  const data = () => {
    // (after a quote nothing is worked out)
    if (is("(")) {
      k++;
      return list(upTo(")", data));
    }
    const value =
      is("-") && k++ < all.length
        ? ((one) => (one instanceof Real ? real(-one.value) : -one))(plain(all[k]))
        : plain(all[k]);
    if (value === undefined) fail(all[k].part);
    k++;
    return value;
  };
  const first = () => {
    if (k >= all.length) fail("the text ends too early");
    const alone = (form) => Object.assign(form, { isAlone: true });
    if (is("!")) {
      k++;
      return alone([sym("not"), first()]);
    }
    if (is("-")) {
      k++;
      const one = first();
      return typeof one === "number"
        ? -one
        : one instanceof Real
          ? real(-one.value)
          : alone([sym("minus"), one]);
    }
    if (is("'")) {
      k++;
      return [sym("quote"), data()];
    }
    let left;
    if (is("(")) {
      // (a + b) is a + b. For !a and a~>b in parentheses that is not certain
      k++;
      const all = upTo(")", () => whole(0));
      const [one] = all;
      if (all.length === 1 && one && one.isAlone) {
        fail("parentheses around one value call it as a function");
      }
      left = all.length === 1 && one && one.isInfix ? one : list(all);
    } else {
      const token = all[k++];
      left = plain(token);
      if (left === undefined) {
        k--;
        fail(token.part);
      }
      if (left instanceof Sym && is("(") && !all[k].isApart) {
        k++;
        left = [left, ...upTo(")", () => whole(0))];
        left.line = token.line;
      }
    }
    for (;;) {
      if (is("~>") || is("->")) {
        const how = all[k++].part === "~>" ? "getSGq" : "getq";
        const name = all[k++].part;
        left = alone([sym(how), left, name[0] === '"' ? name.slice(1, -1) : name]);
      } else if (is("[") && !all[k].isApart) {
        k++;
        const at = whole(0);
        take("]");
        left = alone([sym("arrayref"), left, at]);
      } else if (is(".") && !all[k].isApart) {
        k++;
        left = [sym("getqq"), left, all[k++].part];
      } else return left;
    }
  };
  const whole = (level) => {
    let left = first();
    while (k < all.length && LEVEL[all[k].part] && LEVEL[all[k].part][0] > level) {
      const { part, isApart } = all[k++];
      const [own, name] = LEVEL[part];
      if (/[-+*]/.test(part) && isApart && k < all.length && !all[k].isApart) {
        fail(`" ${part}x" can be read in two ways`);
      }
      const right = whole(part === "=" ? own - 1 : own);
      if (part !== "=") left = [sym(name), left, right];
      else if (left instanceof Sym) left = [sym("setq"), left, right];
      else if (Array.isArray(left) && /^(getSGq|getq|getqq|arrayref)$/.test(left[0].name)) {
        left = [
          sym(
            { getSGq: "setSGq", getq: "putpropq", getqq: "putpropqq", arrayref: "setarray" }[
              left[0].name
            ],
          ),
          ...left.slice(1),
          right,
        ];
      } else fail("nothing can be set there");
      left.isInfix = true;
    }
    return left;
  };
  while (k < all.length) forms.push(whole(0));
  return forms;
}

// ----------------------------------------------------------------------- what it does

const WORDS = {
  any: () => true,
  text: (one) => typeof one === "string",
  name: (one) => typeof one === "string" || one instanceof Sym,
  number: isNumber,
  whole: (one) => typeof one === "number",
  list: isList,
  table: (one) => one instanceof Table,
  symbol: (one) => one instanceof Sym,
};
// The value of a property of a list like (nil a 1 b 2), or of a thing
function property(who, thing, name) {
  if (thing === null) return null;
  if (thing instanceof Thing) {
    if (thing.isGone) throw new SkillError(who, `${thing.kind} is purged/deleted`, thing);
    if (!(name in thing.facts)) {
      throw new SkillError(who, `the stand-in does not know ${thing.kind}~>${name}`);
    } // (Virtuoso would answer nil)
    const value = thing.facts[name];
    return typeof value === "function" ? value() : value;
  }
  if (Array.isArray(thing)) {
    if (thing[0] !== null && !(thing[0] instanceof Thing)) {
      throw new SkillError(
        who,
        "argument #1 should be a property list or a database object",
        thing,
      );
    }
    if (thing[0] instanceof Thing) {
      return who === "getSGq" ? thing.map((one) => property(who, one, name)) : null;
    } // (~> goes through a list)
    const k = thing.findIndex((one, j) => j % 2 === 1 && one instanceof Sym && one.name === name);
    return k < 0 ? null : thing[k + 1];
  }
  throw new SkillError(who, `argument #1 has no property ${name}`, thing);
}

class Skill {
  // `more`: functions of Virtuoso, as { name: [types, run] }: the types of the arguments with "?"
  // at those that can be left out
  constructor(more = {}) {
    Object.assign(this, {
      values: new Map(),
      procedures: new Map(),
      functions: { ...BASE, ...more },
      kept: new Map(),
      depth: 0,
    });
  }
  run(text) {
    let value = null;
    for (const form of parse(text)) value = this.eval(form);
    return value;
  }
  // The names of functions that a text calls and nobody has: also in places that no test comes to
  unknown(text) {
    const found = new Set();
    const forms = parse(text);
    const own = new Set();
    const local = new Set();
    const look = (form, isData) => {
      if (!Array.isArray(form)) return;
      const name = !isData && form[0] instanceof Sym && form[0].name;
      if (name === "procedure") {
        own.add(form[1][0].name);
        return form.slice(2).forEach((one) => look(one));
      }
      if (name === "quote") {
        return void (
          form[1] instanceof Sym &&
          /^[a-z]\w*[A-Z]|^Cwb/.test(form[1].name) &&
          !/^(alphalessp|hspiceD|auCdl|textOnly|setTopLevelAsSubckt)$/.test(form[1].name) &&
          found.add(form[1].name)
        );
      }
      if (name === "let") {
        for (const one of items(form[1])) if (Array.isArray(one)) look(one[1]);
        return form.slice(2).forEach((one) => look(one));
      }
      if (name === "cond") {
        return form.slice(1).forEach((clause) => clause.forEach((one) => look(one)));
      }
      if (name === "foreach" || name === "setof") {
        return form
          .slice(name === "foreach" && form[1].name === "mapcar" ? 3 : 2)
          .forEach((one) => look(one));
      }
      if (name) found.add(name);
      form.slice(name ? 1 : 0).forEach((one) => look(one));
    };
    forms.forEach((one) => look(one));
    return [...found].filter(
      (name) => !own.has(name) && !local.has(name) && !this.functions[name] && !FORMS[name],
    );
  }

  eval(form) {
    if (form instanceof Sym) {
      if (!this.values.has(form.name)) throw new SkillError("eval", "unbound variable", form);
      return this.values.get(form.name);
    }
    if (!Array.isArray(form)) return form;
    const [head, ...rest] = form;
    if (!(head instanceof Sym)) throw new SkillError("eval", "not a function", head);
    const special = FORMS[head.name];
    if (special) return special.call(this, rest);
    return this.call(
      head,
      rest.map((one) => this.eval(one)),
    );
  }
  all(forms) {
    let value = null;
    for (const form of forms) value = this.eval(form);
    return value;
  }
  call(what, given) {
    if (typeof what === "string") what = sym(what);
    if (!(what instanceof Sym)) throw new SkillError("apply", "not a function", what);
    const own = this.procedures.get(what.name);
    if (own) {
      if (own.names.length !== given.length) {
        throw new SkillError(
          what.name,
          `too ${given.length < own.names.length ? "few" : "many"} arguments (${own.names.length} expected, ${given.length} given)`,
          list(given),
        );
      }
      if (this.depth > 400) throw new SkillError(what.name, "it calls itself without an end");
      this.depth++;
      try {
        return this.within(own.names, given, () => this.all(own.body));
      } finally {
        this.depth--;
      }
    }
    const [types, run] = this.functions[what.name] || [];
    if (!run) throw new SkillError("eval", "undefined function", what);
    if (types !== null) {
      const least = types.filter((type) => !/[?*]$/.test(type)).length;
      const isOpen = /\*$/.test(types[types.length - 1] || "");
      if (given.length < least || (given.length > types.length && !isOpen)) {
        throw new SkillError(
          what.name,
          `too ${given.length < least ? "few" : "many"} arguments (${least} expected, ${given.length} given)`,
          list(given),
        );
      }
      given.forEach((one, k) => {
        const type = types[Math.min(k, types.length - 1)].replace(/[?*]$/, "");
        const isRight = type
          .split("|")
          .some((one2) =>
            one2 === "nil"
              ? one === null
              : WORDS[one2]
                ? WORDS[one2](one)
                : one instanceof Thing && one.kind === one2,
          );
        if (!isRight) throw new SkillError(what.name, `argument #${k + 1} should be ${type}`, one);
        if (type !== "any" && one instanceof Thing && one.isGone) {
          throw new SkillError(what.name, `argument #${k + 1} is purged/deleted`, one);
        } // (it can still be looked for in a list)
      });
    }
    const value = run.apply(this, given);
    if (value === undefined || value === false) {
      throw new Error(`${what.name} of the stand-in gives ${value}`);
    }
    if (Array.isArray(value) && !value.length) {
      throw new Error(`${what.name} of the stand-in gives an empty array`);
    }
    return value;
  }
  // Variables are seen by all that is called meanwhile, as in a file with the ending .il
  within(names, values, run) {
    const before = names.map((name) => [name, this.values.has(name), this.values.get(name)]);
    names.forEach((name, k) => this.values.set(name, values[k]));
    try {
      return run();
    } finally {
      for (const [name, was, value] of before.reverse()) {
        if (was) this.values.set(name, value);
        else this.values.delete(name);
      }
    }
  }
  property(who, thing, name) {
    return property(who, thing, name);
  }
  put(who, thing, name, value) {
    if (thing === null) return value; // (~> of nil sets nothing)
    if (!(thing instanceof Thing)) {
      throw new SkillError(who, "argument #1 should be a database object", thing);
    }
    if (thing.isGone) throw new SkillError(who, `${thing.kind} is purged/deleted`, thing);
    if (!thing.set[name]) throw new SkillError(who, `${thing.kind}~>${name} cannot be set`, thing);
    thing.set[name](value);
    return value;
  }
}

const isWord = (one, name) => one instanceof Sym && one.name === name;
const FORMS = {
  quote([one]) {
    return one;
  },
  progn(forms) {
    return this.all(forms);
  },
  if([test, ...rest]) {
    const is = this.eval(test) !== null;
    if (!isWord(rest[0], "then")) {
      if (rest.length > 2 || !rest.length) throw new SkillError("if", "too many arguments");
      return is ? this.eval(rest[0]) : rest.length > 1 ? this.eval(rest[1]) : null;
    }
    const k = rest.findIndex((one) => isWord(one, "else"));
    return this.all(is ? rest.slice(1, k < 0 ? undefined : k) : k < 0 ? [] : rest.slice(k + 1));
  },
  when([test, ...rest]) {
    return this.eval(test) !== null ? this.all(rest) : null;
  },
  unless([test, ...rest]) {
    return this.eval(test) === null ? this.all(rest) : null;
  },
  cond(clauses) {
    for (const [test, ...rest] of clauses) {
      const value = this.eval(test);
      if (value !== null) return rest.length ? this.all(rest) : value;
    }
    return null;
  },
  and(forms) {
    let value = true;
    for (const form of forms) if ((value = this.eval(form)) === null) return null;
    return value;
  },
  or(forms) {
    for (const form of forms) {
      const value = this.eval(form);
      if (value !== null) return value;
    }
    return null;
  },
  let([vars, ...rest]) {
    const own = items(vars).map((one) =>
      Array.isArray(one) ? [one[0].name, this.eval(one[1])] : [one.name, null],
    );
    return this.within(
      own.map(([name]) => name),
      own.map(([, value]) => value),
      () => this.all(rest),
    );
  },
  setq([name, value]) {
    const now = this.eval(value);
    this.values.set(name.name, now);
    return now;
  },
  setSGq([thing, name, value]) {
    return this.put("setSGq", this.eval(thing), name, this.eval(value));
  },
  getSGq([thing, name]) {
    return property("getSGq", this.eval(thing), name);
  },
  getq([thing, name]) {
    return property("getq", this.eval(thing), name);
  },
  getqq([one, name]) {
    return this.kept.get(`${one.name}.${name}`) || null;
  },
  foreach([name, ...rest]) {
    const isMap = isWord(name, "mapcar") && rest.length > 1 && rest[0] instanceof Sym;
    if (isMap) name = rest.shift();
    const all = this.eval(rest[0]);
    if (!isList(all)) throw new SkillError("foreach", "argument #2 should be a list", all);
    const values = this.within([name.name], [null], () =>
      items(all).map((one) => {
        this.values.set(name.name, one);
        return this.all(rest.slice(1));
      }),
    );
    return isMap ? list(values) : all;
  },
  setof([name, from, test, ...more]) {
    if (more.length || test === undefined) throw new SkillError("setof", "it takes one test");
    const all = this.eval(from);
    if (!isList(all)) throw new SkillError("setof", "argument #2 should be a list", all);
    return list(
      this.within([name.name], [null], () =>
        items(all).filter((one) => {
          this.values.set(name.name, one);
          return this.eval(test) !== null;
        }),
      ),
    );
  },
  while([test, ...rest]) {
    while (this.eval(test) !== null) this.all(rest);
    return true;
  },
  procedure([[name, ...vars], ...body]) {
    if (!vars.every((one) => one instanceof Sym)) {
      throw new SkillError("procedure", "bad arguments");
    }
    if (this.functions[name.name] || FORMS[name.name]) {
      throw new SkillError("procedure", "function is write-protected", name);
    }
    this.procedures.set(name.name, { names: vars.map((one) => one.name), body });
    return name;
  },
  unwindProtect([one, last, ...more]) {
    if (more.length || last === undefined) {
      throw new SkillError("unwindProtect", "it takes two forms");
    }
    try {
      return this.eval(one);
    } finally {
      this.eval(last);
    }
  },
  errset([one, , ...more]) {
    if (more.length) throw new SkillError("errset", "too many arguments");
    try {
      return [this.eval(one)];
    } catch (e) {
      if (!(e instanceof SkillError)) throw e;
      this.kept.set("errset.errset", e.kept);
      return null;
    }
  },
  gets([name, port]) {
    return this.call("gets", [name, this.eval(port)]);
  },
};

const yes = (is) => (is ? true : null);
const number = (value, ...of) => (of.some((one) => one instanceof Real) ? real(value) : value);
const fold = (run) =>
  function (...all) {
    return number(
      all.slice(1).reduce((sum, one) => run(sum, amount(one)), amount(all[0])),
      ...all,
    );
  };
const down = (path) => [
  ["list"],
  (value) =>
    [...path].reverse().reduce((one, step) => {
      if (!isList(one)) throw new SkillError(`c${path}r`, "argument #1 should be a list", one);
      return step === "a" ? (one ? one[0] : null) : list(items(one).slice(1));
    }, value),
];
const own = (key) => (typeof key === "string" ? `"${key}` : Array.isArray(key) ? print(key) : key);
const BASE = {
  ...Object.fromEntries(
    [
      "a",
      "d",
      "aa",
      "ad",
      "da",
      "dd",
      "aad",
      "ada",
      "add",
      "daa",
      "dad",
      "dda",
      "ddd",
      "aada",
      "adad",
      "aadd",
      "addd",
    ].map((path) => [`c${path}r`, down(path)]),
  ),
  list: [["any*"], (...all) => list(all)],
  cons: [["any", "list"], (one, all) => [one, ...items(all)]],
  append: [["list", "list*"], (...all) => list(all.flatMap(items))],
  reverse: [["list"], (all) => list([...items(all)].reverse())],
  length: [["list"], (all) => items(all).length],
  nthcdr: [["whole", "list"], (k, all) => list(items(all).slice(k))],
  nth: [["whole", "list"], (k, all) => (k < items(all).length && k >= 0 ? all[k] : null)],
  member: [
    ["any", "list"],
    (one, all) => {
      const k = items(all).findIndex((two) => isEqual(one, two));
      return k < 0 ? null : all.slice(k);
    },
  ],
  assoc: [["any", "list"], (key, all) => items(all).find((one) => isEqual(one[0], key)) || null],
  memq: [
    ["any", "list"],
    (one, all) => {
      const k = items(all).indexOf(one);
      return k < 0 ? null : all.slice(k);
    },
  ],
  remq: [["any", "list"], (one, all) => list(items(all).filter((two) => two !== one))],
  mapcar: [
    ["any", "list", "list*"],
    function (how, ...lists) {
      return list(
        Array.from({ length: Math.min(...lists.map((one) => items(one).length)) }, (_, k) =>
          this.call(
            how,
            lists.map((one) => one[k]),
          ),
        ),
      );
    },
  ],
  apply: [
    ["any", "list"],
    function (how, all) {
      return this.call(how, items(all));
    },
  ],
  sort: [
    ["list", "any"],
    function (all, how) {
      return list(
        [...items(all)].sort((a, b) =>
          this.call(how, [a, b]) !== null ? -1 : this.call(how, [b, a]) !== null ? 1 : 0,
        ),
      );
    },
  ],
  alphalessp: [["name", "name"], (a, b) => yes((a.name || a) < (b.name || b))],
  not: [["any"], (one) => yes(one === null)],
  equal: [["any", "any"], (a, b) => yes(isEqual(a, b))],
  nequal: [["any", "any"], (a, b) => yes(!isEqual(a, b))],
  lessp: [["number", "number"], (a, b) => yes(amount(a) < amount(b))],
  leqp: [["number", "number"], (a, b) => yes(amount(a) <= amount(b))],
  greaterp: [["number", "number"], (a, b) => yes(amount(a) > amount(b))],
  geqp: [["number", "number"], (a, b) => yes(amount(a) >= amount(b))],
  plus: [["number", "number*"], fold((a, b) => a + b)],
  difference: [["number", "number*"], fold((a, b) => a - b)],
  times: [["number", "number*"], fold((a, b) => a * b)],
  minus: [["number"], (a) => number(-amount(a), a)],
  quotient: [
    ["number", "number"],
    (a, b) => {
      if (amount(b) === 0) throw new SkillError("quotient", "division by zero");
      const value = amount(a) / amount(b);
      return a instanceof Real || b instanceof Real ? real(value) : Math.trunc(value);
    },
  ],
  min: [["number", "number*"], (...all) => all.reduce((a, b) => (amount(b) < amount(a) ? b : a))],
  max: [["number", "number*"], (...all) => all.reduce((a, b) => (amount(b) > amount(a) ? b : a))],
  round: [["number"], (a) => Math.round(amount(a))],
  float: [["number"], (a) => real(amount(a))],
  stringp: [["any"], (one) => yes(typeof one === "string")],
  listp: [["any"], (one) => yes(isList(one))],
  boundp: [
    ["symbol"],
    function (one) {
      return this.values.has(one.name) ? list([this.values.get(one.name)]) : null;
    },
  ],
  isCallable: [
    ["symbol"],
    function (one) {
      return yes(this.procedures.has(one.name) || this.functions[one.name]);
    },
  ],
  strcat: [["name", "name*"], (...all) => all.map((one) => one.name || one).join("")],
  lowerCase: [["name"], (one) => (one.name || one).toLowerCase()],
  upperCase: [["name"], (one) => (one.name || one).toUpperCase()],
  substring: [
    ["name", "whole", "whole?"],
    (text, at, length) => (text.name || text).substr(at - 1, length) || null,
  ], // (nil when nothing is left)
  index: [
    ["name", "name"],
    (text, part) => {
      const k = (text.name || text).indexOf(part.name || part);
      return k < 0 ? null : (text.name || text).slice(k);
    },
  ],
  strlen: [["text"], (text) => text.length],
  buildString: [
    ["list", "name?"],
    (all, by = " ") =>
      items(all)
        .map((one) => one.name || one)
        .join(by),
  ],
  parseString: [
    ["name", "name?"],
    (text, by = " \n\t") =>
      list(
        (text.name || text)
          .split(new RegExp(`[${(by.name || by).replace(/[\]\\^-]/g, "\\$&")}]+`))
          .filter(Boolean),
      ),
  ],
  rexCompile: [
    ["name"],
    function (text) {
      this.pattern = new RegExp(text.name || text, "g");
      return true;
    },
  ], // (the way of SKILL differs from that of JavaScript, but not for what is used here)
  rexReplace: [
    ["text", "text", "whole"],
    function (text, by, which) {
      if (which !== 0) throw new SkillError("rexReplace", "only 0 is known here");
      return text.replace(this.pattern, by);
    },
  ],
  sprintf: [
    ["nil", "text", "any*"],
    function (_, form, ...all) {
      return format("sprintf", form, all);
    },
  ],
  error: [
    ["name", "any*"],
    function (text, ...all) {
      const told = format("error", text, all);
      throw Object.assign(new SkillError("error", told), {
        message: told,
        kept: ["error", 0, true, null, [`*Error* ${told}`]],
      });
    },
  ],
  makeTable: [["name", "any?"], (name, none = sym("unbound")) => new Table(name, none)],
  arrayref: [
    ["table|nil", "any"],
    (table, key) => {
      if (!table) throw new SkillError("arrayref", "argument #1 should be a table", table);
      return table.all.has(own(key)) ? table.all.get(own(key)) : table.none;
    },
  ],
  setarray: [
    ["table", "any", "any"],
    (table, key, value) => {
      table.all.set(own(key), value);
      return value;
    },
  ],
  get: [["any", "name"], (thing, name) => property("get", thing, name.name || name)],
  evalstring: [
    ["text"],
    function (text) {
      return this.run(text);
    },
  ],
};
function format(who, text, all) {
  let k = 0;
  const told = text.replace(/%([sdLg%])/g, (_, kind) => {
    if (kind === "%") return "%";
    if (k >= all.length) throw new SkillError(who, "too few arguments for the format", text);
    const one = all[k++];
    if (kind === "s" && !WORDS.name(one)) {
      throw new SkillError(who, "format spec. incompatible with data", text, one);
    }
    if (kind === "d" && typeof one !== "number") {
      throw new SkillError(who, "format spec. incompatible with data", text, one);
    }
    return kind === "L" ? print(one) : kind === "s" ? one.name || one : String(amount(one));
  });
  if (k < all.length) throw new SkillError(who, "too many arguments for the format", text);
  return told;
}

module.exports = {
  Skill,
  SkillError,
  Thing,
  Table,
  Real,
  Key,
  Sym,
  sym,
  real,
  print,
  parse,
  isEqual,
  list,
  items,
  amount,
};
