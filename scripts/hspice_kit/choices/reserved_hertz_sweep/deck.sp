* reserved_hertz_sweep: a loop sweeps a parameter `hertz`
.param hertz=5
v1 a 0 1
r1 a 0 'hertz*1k+1k'
.dc hertz 1 3 1
.print dc i(r1)
.end
