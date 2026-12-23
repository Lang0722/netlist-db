* r_model_numbers: four numbers after the model name and the value of an R line
.model rmod r
.option list
v1 a 0 1
r1 a 0 rmod 2k 0.004 1e-5 3 2
.temp 125
.op
.end
