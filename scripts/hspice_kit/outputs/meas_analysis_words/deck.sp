* meas_analysis_words: the words that name an analysis in a measure
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas ac m0 max v(a)
.meas dc m1 max v(a)
.meas dc_cont m2 max v(a)
.meas ac_cont m3 max v(a)
.meas tran_cont m4 max v(a)
.meas fft m5 max v(a)
.meas env m6 max v(a)
.meas hb m7 max v(a)
.meas hbac m8 max v(a)
.meas hbnoise m9 max v(a)
.meas hbtr m10 max v(a)
.meas sn m11 max v(a)
.meas snac m12 max v(a)
.meas snfd m13 max v(a)
.meas snnoise m14 max v(a)
.meas phasenoise m15 max v(a)
.meas trannoise m16 max v(a)
.meas tran m max v(a)
.end
