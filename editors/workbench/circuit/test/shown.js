// A drawing as the page has it (../media/canvas.js), for the tests: what lights up with each net,
// and all that stands in it.

// `by`: Symbols or Copied. `nodes`: those of each net; `things`: all that is put there, `{ rooms,
// part, nets, at, look, node }`
function shown(by, drawing, point) {
  const nodes = new Map();
  const things = [];
  const put = (group, rooms, make, whose) => {
    const one = { rooms, nets: [], ...whose };
    things.push(one);
    group.append((one.node = make()));
  };
  const { world } = by.draw(drawing, point, put, (net, node) => {
    if (nodes.has(net)) nodes.get(net).push(node);
    else nodes.set(net, [node]);
    return node;
  });
  return { world, nodes, things };
}

// A node of picture.js as one of a document: as much of it as sketch.js asks for
const inPage = ({ tag, attributes, inside }) => ({
  tagName: tag,
  getAttribute: (name) => (attributes.has(name) ? String(attributes.get(name)) : null),
  get children() {
    return inside.filter((one) => one.attributes).map(inPage);
  },
});

// Blocks alone stand beside each other here. In the program that is built elk finds their places
const elk = {
  layout: async (graph) => {
    let x = 20;
    const children = graph.children.map((one) => {
      const at = { ...one, x, y: 20 };
      x += one.width + 200;
      return at;
    });
    return {
      ...graph,
      children,
      edges: graph.edges.map((one) => ({ ...one, sections: [] })),
      width: x + 200,
      height: 60 + Math.max(...children.map((one) => one.height)),
    };
  },
};

module.exports = { shown, inPage, elk };
