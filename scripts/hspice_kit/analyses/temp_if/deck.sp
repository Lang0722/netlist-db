* temp_if: `temper` in an `.if` condition with two temperatures
v1 a 0 1
.if (temper>50)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.temp 25 75
.op
.end
