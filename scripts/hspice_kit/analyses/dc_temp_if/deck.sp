* dc_temp_if: `temper` in an `.if` condition while `.dc temp` runs
v1 a 0 1
.if (temper>50)
r1 a 0 1k
.else
r1 a 0 5k
.endif
.dc temp 25 75 50
.print dc i(r1)
.end
