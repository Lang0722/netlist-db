* quote_open_meas: `.meas dc x find 'v(a)' at='1`
v1 a 0 1
r1 a 0 1k
.dc v1 0 1 1
.meas dc x find v(a) at='1
.end
