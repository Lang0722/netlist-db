// The two lists on the left (trees.js), in the window: what they show, and what is marked in them.
const vscode = require("vscode");
const { Hierarchy, Cells } = require("./trees");

// `side`: the history, which can be there in their place
function listsOf({ context, now, view, side }) {
  const hierarchy = new Hierarchy();
  const cells = new Cells();
  const tree = vscode.window.createTreeView("circuit.hierarchy", {
    treeDataProvider: hierarchy,
    showCollapseAll: true,
  });
  const list = vscode.window.createTreeView("circuit.cells", { treeDataProvider: cells });

  const isThere = () => tree.visible || side.isSeen;
  // The blocks of the netlist on the left, and the keyboard in the drawing. `isElsewhere`: the
  // person has gone on to another page while a large netlist was read, and types there
  async function arrange(isElsewhere) {
    // (the page beside the drawing needs their room)
    if (isFolded) return !isElsewhere && view.isOpen && view.focus();
    if (isElsewhere) {
      const [node] = isThere() ? [] : await hierarchy.getChildren();
      return (
        node &&
        tree.reveal(node, { select: false, focus: false, expand: false }).then(undefined, () => {})
      );
    }
    if (isThere()) return view.isOpen && view.focus();
    // (it takes the keyboard)
    await vscode.commands.executeCommand("workbench.view.extension.circuit");
    view.reveal();
  }

  // The open level is marked in the tree, and its cell in the list of cells. (Not in one that is
  // hidden: that would show it.) One after the other: for a deeper level VS Code takes longer, and
  // the one that is open now has to be the last
  let placing = Promise.resolve();
  const showPlace = () => (placing = placing.then(markPlace, markPlace));
  async function markPlace() {
    const { level: on } = now.shown;
    const node = on && on.path && tree.visible && (await hierarchy.find(on.path));
    if (node && tree.visible) {
      await tree
        .reveal(node, { select: true, focus: false, expand: false })
        .then(undefined, () => {});
    } // (the tree can be a new one by now)
    const row = on && on.cell && list.visible && cells.find(on.cell, on.copies > 0);
    if (row) await list.reveal(row, { select: true, focus: false }).then(undefined, () => {});
  }

  // Without the lists the drawing has more room. They come back, if nobody has opened them or
  // something else in their place meanwhile. The keyboard stays where it is
  let isFolded = false;
  async function fold(is) {
    if (is === isFolded || (is && !tree.visible && !list.visible)) return;
    isFolded = is;
    if (is) return vscode.commands.executeCommand("workbench.action.closeSidebar");
    if (
      await vscode.commands.executeCommand("_circuit.isSideBarOpen").then(undefined, () => false)
    ) {
      return;
    } // (an unmodified VS Code cannot tell)
    const [node] = await hierarchy.getChildren();
    const [row] = node ? [] : await cells.getChildren();
    const how = { select: false, focus: false, expand: false };
    if (node) await tree.reveal(node, how).then(undefined, () => {});
    else if (row) await list.reveal(row, how).then(undefined, () => {});
  }

  // Which of them is there, for the next session. (When one takes the place of the other, both tell
  // it, in any order)
  let keeping;
  function keep() {
    if (side.isSeen) isFolded = false; // (the person has opened it in the place of the blocks)
    clearTimeout(keeping);
    keeping = setTimeout(
      () =>
        !isFolded &&
        context.workspaceState.update("isInFront", side.isSeen ? "history" : tree.visible),
      50,
    );
  }

  const showBlocks = () => hierarchy.show(now.draft || now.engine);
  function showLists() {
    showBlocks();
    cells.show(now.draft ? now.draft.cells : now.rows);
    showMarks();
  }

  function showMarks() {
    const { changes: all } = now.shown;
    hierarchy.compare(all);
    cells.compare(all);
    vscode.commands.executeCommand("setContext", "circuit.isCompared", now.changes !== undefined);
  }

  context.subscriptions.push(
    tree,
    list,
    tree.onDidChangeVisibility(({ visible }) => {
      if (visible) isFolded = false;
      keep();
      if (visible) showPlace(); // (when both are hidden, the other one is the later one to know)
    }),
    list.onDidChangeVisibility(({ visible }) => visible && showPlace()),
  );
  return {
    get isSeen() {
      return isThere();
    },
    show: showLists,
    showBlocks,
    mark: showMarks,
    place: showPlace,
    arrange,
    fold,
    keep,
    cellOf: (name) => cells.find(name),
    // The netlist begins with this level. Without a block in it the tree says so
    begin: (top) =>
      void (tree.message = !top.count
        ? "This file has no cell and no element."
        : top.blocks
          ? undefined
          : "This netlist has no blocks: all of it is in one level."),
  };
}

module.exports = { listsOf };
