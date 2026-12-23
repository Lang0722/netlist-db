* card_in_body: the card of an R line in the body of its subckt
.subckt s p
.model rmod r rsh=100
r1 p 0 rmod l=10u w=1u
.ends
v1 a 0 1
x1 a s
.op
.end
