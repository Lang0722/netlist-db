* ol_lib_bare: a .lib line with no file and no section
.param b=2k
.lib
.param c=3k
v1 1 0 1
rb 1 0 b
rc 1 0 c
.op
.end
