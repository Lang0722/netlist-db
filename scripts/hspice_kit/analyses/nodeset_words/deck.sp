* nodeset_words: a node with no `v()`, `a 0.9`
e1 a 0 vol='-1*tanh(5*v(b))'
e2 b 0 vol='-1*tanh(5*v(a))'
r1 a 0 1k
r2 b 0 1k
.nodeset a -0.9 b 0.9
.op
.end
