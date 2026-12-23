* l_model_numbers: four numbers after the model name and the value of an L line
.model lmod l
.option list
v1 a 0 1
r1 a b 1k
l1 b 0 lmod 1n 0.004 1e-5 3 2
.temp 125
.op
.end
