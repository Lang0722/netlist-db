// What is kept for a netlist from one session to the next.

// `memory`: the one that VS Code has for this plugin
function keptOf(memory) {
  // By the file of the netlist: of the last hundred
  function keepOf(what, file, value) {
    const { [file]: gone, ...others } = memory.get(what, {});
    return memory.update(
      what,
      Object.fromEntries(
        [...Object.entries(others), ...(value ? [[file, value]] : [])].slice(-100),
      ),
    );
  }

  const moreOf = (file) => memory.get("more", {})[file] || [];
  const listingOf = (file) => memory.get("listings", {})[file] || {};
  const seenOf = (file) => memory.get("seen", {})[file] || {};
  return {
    // Files that have cells or models which it lacks: the user has chosen them, and they are read
    // with it each time
    moreOf,
    keepMore: (file, list) => keepOf("more", file, list.length ? list : undefined),
    // `{ file, point, isHidden }`: the listing of its simulation that was chosen, which of the
    // points in it, and whether the user does not want to see it
    listingOf,
    keepListing: (file, more) => keepOf("listings", file, { ...listingOf(file), ...more }),
    putListing: (file, all) => keepOf("listings", file, all), // (as it was before)
    // What the person has seen of its changes, `{ agreed: the id of the version with which they
    // have agreed, isUnseen: something has changed since then }`
    seenOf,
    keepSeen: (file, more) => keepOf("seen", file, { ...seenOf(file), ...more }),
    // When this program has written a netlist that came from Virtuoso, its `mtimeMs`: with another
    // one, somebody has changed it
    wroteAt: (file) => memory.get("written", {})[file],
    keepWritten: (file, time) => keepOf("written", file, time),
  };
}

module.exports = { keptOf };
