* paren_plus_override: an override in parentheses over two lines
.subckt s p w=1
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s w=max(1,
+ 2)
.op
.end
