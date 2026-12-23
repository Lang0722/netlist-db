* reserved_hertz_ac: a parameter `hertz` in an `.ac`
.param hertz=5
v1 a 0 1 ac 1
r1 a 0 'hertz+1k'
.ac lin 2 1k 2k
.print ac i(r1)
.end
