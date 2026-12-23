* scale: resistors and capacitors with a model
.option scale=0.5u list post=0
.model rs r rsh=100 dw=0
.model cs c cox=1e-3 capsw=1e-9
r1 d 0 rs w=2 l=30
r2 d 0 1k w=2 l=30
c1 d 0 cs w=2 l=30
c2 d 0 1p w=2 l=30
vd d 0 1
vg g 0 1
.op
.end
