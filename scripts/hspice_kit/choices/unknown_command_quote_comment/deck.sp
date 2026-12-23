* unknown_command_quote_comment: a `'` after `$`, in a command that HSPICE does not know
v1 a 0 1
r1 a 0 1k
.foo x=1 $ it's
.op
.end
