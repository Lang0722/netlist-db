* quote_open_probe: `.probe dc v(a) 'x`
v1 a 0 1
r1 a 0 1k
.dc v1 0 1 1
.probe dc v(a) 'x
.end
