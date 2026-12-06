* ol_x_plus_eq: a + line that starts with = after an X line
.param b=2k c=3k
.subckt s p q r=1k
r1 p q r
.ends
v1 1 0 1
x1 1 0 s
+ =5
rc 1 0 c
.op
.end
