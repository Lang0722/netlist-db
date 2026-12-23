* pass_word_string
.subckt cell a b w=2
r1 a b 1k
.ends
v1 1 0 1
x1 1 0 cell w=str('nope')
.op
.end
