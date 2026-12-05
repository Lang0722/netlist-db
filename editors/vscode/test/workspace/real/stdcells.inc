.subckt inv a y vdd vss wn=1u lp=0.1u
mp y a vdd vdd pch w='wn*2' l=lp
mn y a vss vss nch w=wn l=lp
.ends inv
