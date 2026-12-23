* reserved_hertz_free_ac: a value reads `hertz`, which no line defines, in an `.ac`
v1 a 0 1 ac 1
r1 a 0 'hertz+1k'
.ac lin 2 1k 2k
.print ac i(r1)
.end
