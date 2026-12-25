* An example for the circuit view: a voltage regulator (LDO) that supplies a ring oscillator and a divider
*
* Change a value here and save the file: the drawing follows.
* Two mistakes are in it on purpose, and "Checks" finds them:
*   1. in error_amp, the gate of MPD2 is on the net pd_n, which nothing drives (it should be pdb)
*   2. in nand2, the bulk of MPB is on vss (it should be vdd)

.option scale=1 post
.param vsup=1.8 vref=0.6

* ---------------------------------------------------------------- logic
.subckt inv a y vdd vss wn=1u wp=2u
MN y a vss vss nch w=wn l=0.1u
MP y a vdd vdd pch w=wp l=0.1u
.ends inv

.subckt nand2 a b y vdd vss
MNA y a mid vss nch w=2u l=0.1u
MNB mid b vss vss nch w=2u l=0.1u
MPA y a vdd vdd pch w=2u l=0.1u
MPB y b vdd vss pch w=2u l=0.1u
.ends nand2

.subckt latch d q ck ckb vdd vss
MNS d ck s vss nch w=1u l=0.1u
MPS d ckb s vdd pch w=2u l=0.1u
XQB s qb vdd vss inv
XQ qb q vdd vss inv
MNK s ckb q vss nch w=0.5u l=0.1u
MPK s ck q vdd pch w=1u l=0.1u
.ends latch

.subckt div2 ck out vdd vss
XCKB ck ckb vdd vss inv
XM db m ckb ck vdd vss latch
XS m q ck ckb vdd vss latch
XDB q db vdd vss inv
XOUT q out vdd vss inv wn=4u wp=8u
.ends div2

.subckt ring_osc en out vdd vss
XEN en s5 s1 vdd vss nand2
XI2 s1 s2 vdd vss inv
XI3 s2 s3 vdd vss inv
XI4 s3 s4 vdd vss inv
XI5 s4 s5 vdd vss inv
XBUF s5 out vdd vss inv wn=4u wp=8u
.ends ring_osc

* ---------------------------------------------------------------- analog
.subckt bias_gen vbn vdd vss
MP1 nref nref vdd vdd pch w=4u l=0.5u
MP2 vbn nref vdd vdd pch w=4u l=0.5u
MN1 vbn vbn vss vss nch w=2u l=0.5u
MN2 nref vbn nsrc vss nch w=2u l=0.5u m=4
RS nsrc vss 4k
.ends bias_gen

.subckt error_amp inp inn out vbn pd vdd vss
MN0 tail vbn vss vss nch w=4u l=0.5u m=2
MN1 mirror inp tail vss nch w=10u l=0.2u
MN2 out inn tail vss nch w=10u l=0.2u
MP3 mirror mirror vdd vdd pch w=6u l=0.5u
MP4 out mirror vdd vdd pch w=6u l=0.5u
XPDB pd pdb vdd vss inv
MPD out pdb vdd vdd pch w=2u l=0.1u
MPD2 mirror pd_n vdd vdd pch w=2u l=0.1u
.ends error_amp

.subckt ldo vin vout vref pd vss
XBIAS vbn vin vss bias_gen
XAMP vfb vref gate vbn pd vin vss error_amp
MPASS vout gate vin vin pch w=50u l=0.2u m=16
R1 vout vfb 120k
R2 vfb vss 120k
CFF vout vfb 2p
.ends ldo

* ---------------------------------------------------------------- the test bench
VSUP vin 0 'vsup'
VREF vref 0 'vref'
VPD pd 0 0
VEN en 0 pwl(0 0 1n 0 1.1n 1.2)
XLDO vin vcore vref pd 0 ldo
COUT vcore 0 1n
XOSC en clk vcore 0 ring_osc
XDIV clk clk_div vcore 0 div2
CLOAD clk_div 0 50f

.model nch nmos level=1 vto=0.4 kp=300u lambda=0.1
.model pch pmos level=1 vto=-0.4 kp=100u lambda=0.1
.tran 10p 40n
.end
