* tran_key_after_start: another key after `start=`: `start=2n delmax=0.5n`
v1 a 0 1
r1 a 0 1k
.tran 1n 5n start=2n delmax=0.5n
.print tran v(a)
.end
