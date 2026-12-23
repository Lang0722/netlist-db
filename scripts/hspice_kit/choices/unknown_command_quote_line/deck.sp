* unknown_command_quote_line: a `'` that ends on a `+` line, in a command that HSPICE does not know
v1 a 0 1
r1 a 0 1k
.foo x='1
+ 2'
.op
.end
