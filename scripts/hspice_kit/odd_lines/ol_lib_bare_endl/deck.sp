* ol_lib_bare_endl: a .lib line with no words, a .param line, then .endl
.param b=2k
.lib
.param c=3k
.endl
v1 1 0 1
rb 1 0 b
rc 1 0 c
.op
.end
