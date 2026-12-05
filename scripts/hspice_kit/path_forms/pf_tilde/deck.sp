* pf_tilde: an .include path that starts with ~/ and a file that is not there
.param b=2k
.include '~/pf_not_there.inc'
v1 1 0 1
rb 1 0 b
.op
.end
