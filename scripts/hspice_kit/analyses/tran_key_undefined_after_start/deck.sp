* tran_key_undefined_after_start: a key after `start=` whose value no parameter has
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 5n start=2n method=gear
.print tran v(b)
.end
