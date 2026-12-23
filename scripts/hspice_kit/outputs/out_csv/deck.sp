* out_csv: format=csv file=x.csv, as Xyce has it
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.tran 1n 2n
.print tran format=csv file=x.csv v(a) v(b)
.end
