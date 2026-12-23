* meas_noise_word: .meas noise with a .noise line
v1 a 0 dc 0 ac 1
r1 a b 1k
c1 b 0 1n
.ac dec 10 1k 1meg
.noise v(b) v1 10
.meas noise m1 find onoise at=10k
.meas ac m2 find vm(b) at=10k
.print ac vm(b)
.end
