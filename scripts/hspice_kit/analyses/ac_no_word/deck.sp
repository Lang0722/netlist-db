* ac_no_word: a sweep with no word `sweep`
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
c1 b 0 1n
.ac dec 1 1k 100k k 1 2 1
.print ac vm(b)
.end
