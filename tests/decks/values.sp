* The value of a parameter.
.option tnom=27
.temp 85 125
* numbers and units
.param n1=2.5u n2=1meg n3=1e-3k n4=10pF n5=20db n6=1mil n7=3x
* operators: `**` and `^` are the power, read from the left
.param o1='1+2*3' o2='(1+2)*3' o3='2**3**2' o4='-2**2' o5='(-2)**1.5' o6='10-3-2'
.param o7='8/2/2' o8='1.5--10' o9='1/0' o10='0/0' o11='1>0?0>1?4:8:9' o12='!0 && (1 || 0)'
* comparisons have a tolerance
.param c1='0.1*3==0.3' c2='1 < 1+1e-14' c3='1e-300==0' c4='1e-29 && 1' c5='1e-28 && 1'
* functions
.param f1='sqrt(-4)' f2='log(-100)' f3='exp(1000)' f4='pow(2,3.7)' f5='pwr(-2,2)'
.param f6='int(2.7)+nint(2.5)' f7='sin(pi/2)' f8='db(0)' f9='asin(2)' f10='max(1,2)'
.param f11='agauss(1u,0.1u,3)' f12='sgn(-3)' f13='fmod(-5,3)' f14='sign(2,-1)'
* functions of the user
.param area(w,l)='w*l' twice(x)='2*x'
.param u1='area(2,3)' u2='twice(area(1,twice(2)))' u3='area(1)' u4='nofunc(1)'
.param max(a,b)='a+b' u5='max(1,2)'
* a chain of parameters, in any order
.param p3='p2+1' p2='p1+1' p1=1
* at the top level, a value that reads its own name is a loop
.param again=1
.param again='again+1'
* errors
.param e1='e2' e2='e1' e3='nowhere+1' e4='2*' e5='(1' e6='1 2'
* the temperature (the first value of `.temp`; `tnom` is no parameter), and
* what only a simulation gives
.param t1='temper' t2='temper-tnom' t3='time' t4='hertz'
* a branch of a block
.if (p3 == 3)
.param b1='p3*2'
.else
.param b1=0
.endif
.param after='b1+1'
.end
