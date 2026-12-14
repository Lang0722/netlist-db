* `.if` blocks: only the lines of the branch that holds are in the netlist.
.param corner=2 wide=1
.model nch nmos level=54
.model pch pmos level=54

.if (corner == 1)
M1 d g s b nch l=1u w=1u
.elseif (corner == 2)
M2 d g s b nch l=2u w=2u
.param lg=0.2u
  .if (wide)
M3 d g s b pch l=lg w=10u
  .else
M4 d g s b pch l=lg w=1u
  .endif
.else
M5 d g s b nch l=3u w=3u
.endif

* a parameter and a model set in a branch
.if (wide > 0)
.param wsel=7u
.model sel nmos level=1
.else
.param wsel=1u
.endif
M6 d g s b sel l=lg w=wsel

* a block in a subckt reads the parameters of the instance
.subckt cell a b fast=0
.if (fast)
M1 a b a b nch l=0.1u w=1u
.else
M1 a b a b pch l=0.1u w=1u
.endif
.ends
X1 a b cell
X2 a b cell fast=1
X3 a b cell fast='corner-2'

* a condition that cannot be computed: no branch of the block is used
.if (nowhere > 1)
M7 d g s b nch l=1u w=1u
.else
M8 d g s b nch l=1u w=1u
.endif

* no branch holds
.if (corner == 5)
M9 d g s b nch l=1u w=1u
.endif

* a subckt defined in a branch
.if (corner == 2)
.subckt pick a b
M1 a b a b nch l=1u w=1u
.ends
.else
.subckt pick a b
M1 a b a b pch l=1u w=1u
.ends
.endif
X4 a b pick
.end
