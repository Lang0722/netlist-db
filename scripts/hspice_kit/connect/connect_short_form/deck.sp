* connect_short_form: a short form of the command (.conn a b): read as .connect, or an unknown command
.option node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.conn a b
.op
.end
