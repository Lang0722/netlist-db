* reserved_hertz_free_chain: a parameter reads `hertz`, which no line defines, in an `.ac`
.param q='hertz*2'
v1 a 0 1 ac 1
r1 a 0 'q+1k'
.ac lin 2 1k 2k
.print ac i(r1)
.end
