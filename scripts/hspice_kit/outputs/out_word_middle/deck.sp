* out_word_middle: a word that is no output, between two
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.tran 1n 2n
.print tran v(a) k v(b)
.end
