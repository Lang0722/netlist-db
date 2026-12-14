* Bins of a model: `name.N` with LMIN <= L < LMAX and WMIN <= W < WMAX.
.model nch.1 nmos level=54 lmin=1e-6 lmax=1e-5 wmin=1e-6 wmax=1e-4
.model nch.2 nmos level=54 lmin=1.8e-7 lmax=1e-6 wmin=1e-6 wmax=1e-4
.model nch.3 nmos level=54 lmin=1.8e-7 lmax=1e-6 wmin=2.2e-7 wmax=1e-6
.model nch.4 nmos level=54 lmin=5e-8 lmax=1e-7 wmin=1e-7 wmax=1e-4
.model nch.5 nmos level=54 lmin=1e-7 lmax=1.8e-7 wmin=1e-7 wmax=1e-4
* a model of the name itself: no selection
.model nmod nmos level=1
.model nmod.1 nmos level=1
* limits that are expressions, read where the MOSFET is
.model pch.1 pmos lmin='lg/2' lmax='lg*2' wmin=0 wmax=1
.model pch.2 pmos lmin='lg*2' lmax=1 wmin=0 wmax=1
* a bin without all four limits
.model half.1 nmos lmin=1e-7 lmax=1e-6
* a FinFET (level 72): bins by L and NFIN
.model fin.1 nmos level=72 lmin=1e-8 lmax=1e-7 nfinmin=1 nfinmax=4
.model fin.2 nmos level=72 lmin=1e-8 lmax=1e-7 nfinmin=4 nfinmax=100
* not MOSFET models
.model dio d level=1
.model dio.1 d lmin=0 lmax=1 wmin=0 wmax=1

.param lg=0.18u wn='2*0.5u'
M1 d g s b nch l=lg w=wn
M2 d g s b nch l=0.18u w=0.5u
M3 d g s b nch l=2u w=10u
* 0.1u is 1.0000000000000001e-7: equal to LMAX of nch.4
M4 d g s b nch l=0.1u w=1u
M5 d g s b NCH l=1u w=0.5u
M6 d g s b nmod l=1u w=1u
M7 d g s b nomodel l=1u w=1u
M8 d g s b nch l=lx w=1u
M9 d g s b pch l=lg w=1u
M10 d g s b pch l='lg*2' w=1u
M11 d g s b pch l='lg/4' w=1u
M12 d g s b half l=0.5u w=1u
M13 d g s b fin l=2e-8 nfin=2
M14 d g s b fin l=2e-8 nfin=4
M15 d g s b fin l=2e-8 nfin=200
M16 d g s b dio l=1u w=1u
* a bin cannot be named in full
M17 d g s b nch.3 l=1u w=1u
* the edge of a bin has a tolerance
M18 d g s b nch l=0.9999999999999999u w=2u
M19 d g s b nch l=1.8e-7 w=0.99999999u
* with NF, the width of one finger is the W of the bin
M20 d g s b nch l=1u w=2u nf=4
.end
