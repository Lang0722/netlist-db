* tran_six_dec: four numbers as ngspice writes them: `1n 5n 0 0.5n`
v1 a 0 1
r1 a 0 1k
.tran 1n 5n 0 0.5n
.print tran v(a)
.end
