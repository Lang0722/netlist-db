* rn_quoted_area: an expression in quotes in the place of the area of a D line
.param k=1.5
.model dio d is=1e-14
v1 a 0 0.6
d1 a 0 dio '2*k'
d2 a 0 dio 3
.op
.end
