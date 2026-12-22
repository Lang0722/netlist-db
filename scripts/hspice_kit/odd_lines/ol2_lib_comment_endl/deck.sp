* ol2_lib_comment_endl: a .lib line with only a comment, a .param line, then .endl
.param b=2k
.lib $ a comment
.param c=3k
.endl
v1 1 0 1
rb 1 0 b
rc 1 0 c
.op
.end
