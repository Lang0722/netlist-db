* unknown_command_apostrophe: a word with a `'` in a command that HSPICE does not know
v1 a 0 1
r1 a 0 1k
.foo it's
.op
.end
