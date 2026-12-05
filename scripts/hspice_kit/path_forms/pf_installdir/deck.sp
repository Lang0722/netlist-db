* pf_installdir: an .include path with $installdir, which HSPICE defines itself, and a file that is not there
.param b=2k
.include '$installdir/pf_not_there.inc'
v1 1 0 1
rb 1 0 b
.op
.end
