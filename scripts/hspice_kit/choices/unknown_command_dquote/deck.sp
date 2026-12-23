* unknown_command_dquote: a `"` with no end in a command that HSPICE does not know
v1 a 0 1
r1 a 0 1k
.foo x="1
.op
.end
