* X lines that cannot be followed, and blocks that are not well formed.
.model nch nmos level=54
.subckt cell a b
M1 a b a b nch l=1u w=1u
.ends
* defined twice: the later definition is used
.subckt twice a b
M1 a b a b nch l=1u w=1u
.ends
.subckt twice a b
M1 a b a b nch l=2u w=2u
M2 a b a b nch l=2u w=2u
.ends
* calls itself, directly and through another subckt
.subckt loop a b
M1 a b a b nch l=1u w=1u
X1 a b loop
.ends
.subckt ping a b
X1 a b pong
.ends
.subckt pong a b
M1 a b a b nch l=1u w=1u
X1 a b ping
.ends

X1 a b cell
X2 a cell
X3 a b c cell
X4 a b nowhere
X5 a b twice
X6 a b loop
X7 a b ping
X8 a b cell l=
M1 d g s b nch l=1u w=1u

.else
M2 d g s b nch l=1u w=1u
.endif
.if (1)
M3 d g s b nch l=1u w=1u
.else
.elseif (1)
M4 d g s b nch l=1u w=1u
.else
M5 d g s b nch l=1u w=1u
.if (1)
M6 d g s b nch l=1u w=1u
