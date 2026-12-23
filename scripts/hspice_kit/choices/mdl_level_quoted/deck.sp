* the level of a mosfet card: a number in quotes
.param lv=1 lx=3
.model n nmos level='1' vto=0.4
m1 d g 0 0 n l=1u w=2u
vd d 0 1
vg g 0 1
rd d 0 1k
rg g 0 1k
.op
.end
