.subckt inv a y vdd vss wn=1u
mn y a vss vss nch w=wn
mp y a vdd vdd pch w='wn*2'
.ends inv
