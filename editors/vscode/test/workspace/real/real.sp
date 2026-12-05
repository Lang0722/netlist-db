* real deck
.option post
.param vdd=1.8 w=5u
.include 'stdcells.inc'
.lib 'pdk.lib' tt
.global vdd! gnd!
vsup vdd 0 vdd
x1 in mid vdd 0 inv wn=2u
x2 mid out vdd 0 inv
+ wn='w*2'
xb out tie buf2
m9 out in 0 0 nch w=w l=0.1u
r1 out 0 'vdd*1k'
c1 out 0 1p
.subckt buf2 a y
xa a m vdd 0 inv
xb m y vdd 0 inv wn=3u
.ends buf2
x9 in out nosuch
.end
