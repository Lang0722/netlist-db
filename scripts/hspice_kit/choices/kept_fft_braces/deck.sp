* kept_fft_braces: `{}` in a command that HSPICE knows
v1 a 0 sin(0 1 1meg)
r1 a 0 1k
.tran 10n 2u
.fft {v(a)}
.end
