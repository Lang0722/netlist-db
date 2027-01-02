// The drawings of the levels. They are made beside the page, in threads of their own: so the page
// moves and answers meanwhile, however large a level is. The last ones are kept, so the way back is
// immediate, and one can be made `ahead` that the user may want next.
//
// VS Code lets a page start a thread only from a text that the page has itself. Where even that
// does not work, the page draws alone.
const Drawings = (() => {
  const THREADS = 2;
  const KEPT = 100;
  // so many drawings are kept, while they have not more parts than this together
  const PARTS = 40000;
  const kept = new Map();
  const jobs = new Map(); // by their keys; `jobs`: those that are being made, or wait
  let threads = [];
  let source;
  let isAlone = false;
  let widthsNow = () => ({});
  let elk;
  let line = Promise.resolve();

  // What a thread does: `Schematic` and `ELK` are there. This function goes there as a text, so it
  // knows nothing of the page
  function work() {
    const elk = new ELK();
    let widths = {};
    const { measure } = Schematic.style;
    Schematic.style.measure = (text, size) => {
      let sum = 0;
      for (const c of String(text)) sum += widths[c] ?? measure(c, 1);
      return sum * size;
    };
    self.onmessage = async ({ data }) => {
      if (data.widths) return void (widths = data.widths);
      try {
        const { sheet, ...drawing } = (await Schematic.layout(
          data.level,
          elk,
          data.hasPoint,
          data.like,
        )) || { isNone: true };
        self.postMessage({ drawing });
      } catch (e) {
        self.postMessage({ fault: String((e && e.message) || e) });
      }
    };
    self.postMessage({ isReady: true });
  }

  const urlOf = (name) =>
    document.querySelector('script[src$="/schematic.js"]').src.replace("schematic.js", name);
  // (elk takes a thread without a document for one of its own)
  const readSource = () =>
    (source ||= Promise.all(
      ["elk.bundled.js", "schematic.js"].map(async (name) => (await fetch(urlOf(name))).text()),
    ).then(([elk, schematic]) =>
      URL.createObjectURL(
        new Blob(
          [
            "const ELK = (() => { const document = {}, module = { exports: {} }, exports = module.exports;\n",
            elk,
            "\nreturn module.exports; })();\n",
            schematic,
            `\n(${work})();`,
          ],
          { type: "text/javascript" },
        ),
      ),
    ));
  function begin() {
    const one = { job: undefined, worker: undefined };
    let late;
    threads.push(one);
    one.isReady = readSource()
      .then(
        (url) =>
          new Promise((done, fail) => {
            late = setTimeout(() => fail(new Error("it does not start")), 20000);
            one.worker = new Worker(url);
            one.worker.onerror = (e) => {
              e.preventDefault();
              fail(new Error(e.message));
              stop();
            };
            one.worker.onmessage = ({ data }) => {
              if (data.isReady) {
                one.worker.postMessage({ widths: widthsNow() });
                return done();
              }
              const { job } = one;
              one.job = undefined;
              if (job && data.fault !== undefined) job.fail(new Error(data.fault));
              else if (job) finish(job, data.drawing);
              run();
            };
          }),
      )
      .finally(() => clearTimeout(late));
    one.isReady.catch(stop);
    return one;
  }
  // No thread works here: what they had to do, and all else, the page does itself. Nothing is made
  // ahead then
  function stop() {
    if (isAlone) return;
    isAlone = true;
    const left = threads.map(({ job }) => job).filter(Boolean);
    for (const { worker } of threads) if (worker) worker.terminate();
    threads = [];
    for (const job of [...jobs.values()]) {
      if (job.isAhead) job.fail(new Error("not now"));
      else if (left.includes(job)) drawHere(job);
    }
    run();
  }
  const elkHere = {
    layout: async (graph) =>
      (
        await (elk ||= new Promise((done, fail) =>
          document.head.append(
            h("script", {
              src: urlOf("elk.bundled.js"),
              onload: () => done(new ELK()),
              onerror: () => fail(new Error("elk.bundled.js is missing")),
            }),
          ),
        ))
      ).layout(graph),
  };
  // (one after the other: they share the desk of the router)
  const drawHere = (job) =>
    (line = line.then(async () => {
      try {
        const { sheet, ...drawing } = (await Schematic.layout(
          structuredClone(job.level),
          elkHere,
          job.hasPoint,
          job.like,
        )) || { isNone: true };
        finish(job, drawing);
      } catch (e) {
        job.fail(e);
      }
    }));

  function finish({ key, done }, drawing) {
    const one = drawing.isNone ? undefined : drawing;
    keep(key, one);
    jobs.delete(key);
    done(one);
  }
  function keep(key, drawing) {
    kept.delete(key);
    kept.set(key, drawing);
    let sum = [...kept.values()].reduce((sum, one) => sum + (one ? one.parts.length : 0), 0);
    for (const [old, one] of kept) {
      if (old === key || (kept.size <= KEPT && sum <= PARTS)) break;
      kept.delete(old);
      sum -= one ? one.parts.length : 0;
    }
  }

  // The next ones of those that wait. The first thread stays free for what the user asks for
  function run() {
    const waiting = [...jobs.values()]
      .filter((job) => !job.isBegun)
      .sort((a, b) => a.isAhead - b.isAhead);
    for (const job of waiting) {
      const busy = threads.filter((one) => one.job).length;
      if (isAlone ? job.isAhead : busy >= (job.isAhead ? THREADS - 1 : THREADS)) return;
      job.isBegun = true;
      if (isAlone) {
        drawHere(job);
        continue;
      }
      const free = threads.filter((thread) => !thread.job);
      const one = (job.isAhead ? threads.length === THREADS && free.at(-1) : free[0]) || begin();
      one.job = job;
      one.isReady.then(
        () =>
          one.job === job &&
          one.worker.postMessage({ level: job.level, hasPoint: job.hasPoint, like: job.like }),
        () => {},
      );
    }
  }

  // The drawing of a level (Schematic.layout), or undefined if it has none. With an operating point
  // there is room for its values, whatever they are: so another point has the same drawing. `like`:
  // where all is in another version (Schematic.placesOf), so that little moves
  function of(level, isAhead = false, like = undefined) {
    const hasPoint = Boolean(level.volts);
    const key = Schematic.keyOf(level, hasPoint) + (like ? JSON.stringify(like) : "");
    if (kept.has(key)) {
      const one = kept.get(key);
      keep(key, one);
      return Promise.resolve(one);
    }
    const known = jobs.get(key);
    if (known) {
      known.isAhead &&= isAhead;
      run();
      return known.drawing;
    }
    const job = { key, level, hasPoint, like, isAhead, isBegun: false };
    job.drawing = new Promise((done, fail) =>
      Object.assign(job, {
        done,
        fail: (e) => {
          jobs.delete(key);
          fail(e);
        },
      }),
    );
    jobs.set(key, job);
    run();
    return job.drawing;
  }

  // The first thread begins while the user has not opened anything yet. `widths()`: those of the
  // letters in the font of the page
  function start(widths) {
    widthsNow = widths;
    begin();
  }

  return {
    of,
    start,
    ahead: (level) => (isAlone ? undefined : of(level, true).catch(() => undefined)),
    isAlone: () => isAlone,
  };
})();
