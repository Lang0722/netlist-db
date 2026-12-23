* dc_words_after: a word after a complete line: `1 2 1 foo`
v1 a 0 1
r1 a 0 1k
.dc v1 1 2 1 foo
.print dc v(a)
.end
