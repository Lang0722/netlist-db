* dc_sweep_alone: `sweep` with nothing after it
v1 a 0 1
r1 a 0 1k
.dc v1 1 2 1 sweep
.print dc v(a)
.end
