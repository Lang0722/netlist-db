* nodeset_unknown: a node that no line has
e1 a 0 vol='-1*tanh(5*v(b))'
e2 b 0 vol='-1*tanh(5*v(a))'
r1 a 0 1k
r2 b 0 1k
.nodeset v(nosuch)=1 v(a)=0.9 v(b)=-0.9
.op
.end
