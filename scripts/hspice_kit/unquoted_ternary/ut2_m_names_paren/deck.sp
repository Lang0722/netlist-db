* ut2_m_names_paren: a conditional of names on an M line, in parentheses
.model n nmos level=54
.param k=2u j=3u
M1 d g 0 0 n l=1u w=(k>j)?j:k
Vd d 0 1
Vg g 0 1
.option list nomod post=0
.op
.end
