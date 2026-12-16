* The forms of a MOSFET line.
.option scale=1 defl=3u defw=4u
.model nch nmos level=54
.param lg=0.5u wn=2u

* L and W by place, by name, mixed
M1 d g s b nch 1u 2u
M2 d g s b nch l=1u w=2u
M3 d g s b nch 1u w=2u
M4 d g s b nch W=2u L=1u
M5 d g s b nch lg wn
M6 d g s b nch 'lg*2' 'wn/2'
M7 d g s b nch 1u
* no size: `defl` and `defw`
M8 d g s b nch
* three nodes, and more than four
M9 d g s nch l=1u w=2u
M10 d g s b e nch l=1u w=2u
M11 d g s b e f g2 nch l=1u w=2u
M12 d g s b e f g h nch l=1u w=2u
* a word that starts with a digit in the place of the model
M13 d g s b 5 nch l=1u w=2u
M14 d g s b 2n7002 l=1u w=2u
* NF, M and other keys
M15 d g s b nch l=1u w=8u nf=4
M16 d g s b nch l=1u w=8u nf=4 m=2
M17 d g s b nch l=1u w=8u nf='2*2' ad=1p as=1p
M18 d g s b nch l=1u w=8u wnflag=0 nf=4
M19 d g s b nch l=1u w=8u wnflag=1 nf=4
* a word without a value
M20 d g s b nch l=1u w=2u OFF
M21 d g s b nch OFF l=1u w=2u
* a line that goes on
M22 d g s b nch
+ l=1u
+ w=2u
* sizes HSPICE stops at
M23 d g s b nch l=0 w=2u
M24 d g s b nch l=1u w=-2u
M25 d g s b nch l=1u w=2u m=-1
* NF that is no count of fingers
M26 d g s b nch l=1u w=2u nf=0
M27 d g s b nch l=1u w=2u nf=2.5
* values that cannot be computed
M28 d g s b nch l='lg*' w=2u
M29 d g s b nch l=nowhere w=2u
M30 d g s b nch l=1u w='f(2)'
* a key given twice: the last value
M31 d g s b nch l=1u l=2u w=2u
.end
