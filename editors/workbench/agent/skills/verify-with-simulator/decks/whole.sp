* A netlist that is a complete deck, run as it is, with the nets of one block saved
* Its own sources and analyses run. This file adds only what is written and measured, and leaves the netlist alone.
* HSPICE goes on after the .end of an included file, with a warning. The included file must not begin with a title:
* its first line is a comment (*), as in every netlist of Virtuoso. If it has .alter, or another simulator stops at
* that .end, copy the netlist and write these lines into the copy, before the first .alter.
.include 'netlist.sp'
.option post=1 probe artist=0 psf=0
.probe tran v(vcore) v(xldo.gate) v(xldo.vfb) i1(xldo.mpass)
.meas tran vcore_end find v(vcore) at=39n
.end
