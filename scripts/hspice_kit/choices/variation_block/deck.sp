* variation_block: a `.variation` block
.model nch nmos level=1 vto=0.5
v1 a 0 1
r1 a 0 1k
.variation
.global_variation
parameter p1=n()
.end_global_variation
.end_variation
.op
.end
