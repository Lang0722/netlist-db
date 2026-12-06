* hx_60
.model n nmos level=54
.param k=2u j=3u
M1 d g 0 0 n l=1u w=k?j:1
Vd d 0 1
Vg g 0 1
Vs s 0 0
.option list nomod post=0
.end
