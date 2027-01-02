* signals.sp: a small chip for the questions that follow signals. Two rows of registers with their
* gates, a RAM, and a regulator.
.global vdd
.model nch nmos level=1 vto=0.4
.model pch pmos level=1 vto=-0.4

.subckt inv a y
mn y a 0 0 nch w=1u l=0.1u
mp y a vdd vdd pch w=2u l=0.1u
.ends

.subckt nd2 a b y
mn1 y a n1 0 nch w=2u l=0.1u
mn2 n1 b 0 0 nch w=2u l=0.1u
mp1 y a vdd vdd pch w=2u l=0.1u
mp2 y b vdd vdd pch w=2u l=0.1u
.ends

* joins a and y while c is high (cn is its inverse)
.subckt tg a y c cn
mn y c a 0 nch w=1u l=0.1u
mp y cn a vdd pch w=2u l=0.1u
.ends

* a register: two latches of inverters and transmission gates
.subckt ff d ck q
xc1 ck cn inv
xc2 cn cp inv
xt1 d m cn cp tg
xm1 m mb inv
xm2 mb mf inv
xt2 mf m cp cn tg
xt3 mb s cp cn tg
xs1 s q inv
xs2 q sf inv
xt4 sf s cn cp tg
.ends

.subckt lane d[0] d[1] d[2] d[3] q[0] q[1] q[2] q[3] ck en
xb1 ck ckb inv
xb2 ckb cki inv
xn0 d[0] en n[0] nd2
xf0 n[0] cki q[0] ff
xn1 d[1] en n[1] nd2
xf1 n[1] cki q[1] ff
xn2 d[2] en n[2] nd2
xf2 n[2] cki q[2] ff
xn3 d[3] en n[3] nd2
xf3 n[3] cki q[3] ff
.ends

* a memory cell of six transistors
.subckt bit bl blb wl
mn1 t c 0 0 nch w=2u l=0.1u
mp1 t c vdd vdd pch w=1u l=0.1u
mn2 c t 0 0 nch w=2u l=0.1u
mp2 c t vdd vdd pch w=1u l=0.1u
ma1 bl wl t 0 nch w=1u l=0.1u
ma2 blb wl c 0 nch w=1u l=0.1u
.ends

.subckt ram wl[0] wl[1] wl[2] wl[3] q[0] q[1] q[2] q[3] pc
xc0_0 bl[0] blb[0] wl[0] bit
xc0_1 bl[1] blb[1] wl[0] bit
xc0_2 bl[2] blb[2] wl[0] bit
xc0_3 bl[3] blb[3] wl[0] bit
xc1_0 bl[0] blb[0] wl[1] bit
xc1_1 bl[1] blb[1] wl[1] bit
xc1_2 bl[2] blb[2] wl[1] bit
xc1_3 bl[3] blb[3] wl[1] bit
xc2_0 bl[0] blb[0] wl[2] bit
xc2_1 bl[1] blb[1] wl[2] bit
xc2_2 bl[2] blb[2] wl[2] bit
xc2_3 bl[3] blb[3] wl[2] bit
xc3_0 bl[0] blb[0] wl[3] bit
xc3_1 bl[1] blb[1] wl[3] bit
xc3_2 bl[2] blb[2] wl[3] bit
xc3_3 bl[3] blb[3] wl[3] bit
mp0 bl[0] pc vdd vdd pch w=4u l=0.1u
mq0 blb[0] pc vdd vdd pch w=4u l=0.1u
xs0 blb[0] q[0] inv
mp1 bl[1] pc vdd vdd pch w=4u l=0.1u
mq1 blb[1] pc vdd vdd pch w=4u l=0.1u
xs1 blb[1] q[1] inv
mp2 bl[2] pc vdd vdd pch w=4u l=0.1u
mq2 blb[2] pc vdd vdd pch w=4u l=0.1u
xs2 blb[2] q[2] inv
mp3 bl[3] pc vdd vdd pch w=4u l=0.1u
mq3 blb[3] pc vdd vdd pch w=4u l=0.1u
xs3 blb[3] q[3] inv
.ends

* an amplifier, a pass transistor and a divider
.subckt ldo ref out bias
mt tail bias 0 0 nch w=2u l=1u
m1 g ref tail 0 nch w=10u l=0.5u
m2 x fb tail 0 nch w=10u l=0.5u
m3 g x vdd vdd pch w=5u l=0.5u
m4 x x vdd vdd pch w=5u l=0.5u
mpass out g vdd vdd pch w=1000u l=0.1u
r1 out fb 20k
r2 fb 0 20k
.ends

xl0 in[0] in[1] in[2] in[3] w[0] w[1] w[2] w[3] ck en lane
xl1 w[0] w[1] w[2] w[3] wl[0] wl[1] wl[2] wl[3] ck en lane
xram wl[0] wl[1] wl[2] wl[3] out[0] out[1] out[2] out[3] pc ram
xldo vref vreg vb ldo
rload vreg 0 1k
cload vreg 0 1u
vdd vdd 0 1.8
vref vref 0 0.6
vb vb 0 0.7
ven en 0 1.8
vpc pc 0 0
vck ck 0 pulse(0 1.8 1n 50p 50p 5n 10n)
vin0 in[0] 0 0
vin1 in[1] 0 1.8
vin2 in[2] 0 0
vin3 in[3] 0 1.8
.tran 10p 100n
.end
