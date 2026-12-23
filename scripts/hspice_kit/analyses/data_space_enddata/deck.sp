* data_space_enddata: spaces before `.enddata`, a comment and an empty line in the rows
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1 $ one
* two

  2
  .enddata
.dc data=d1
.print dc i(r1)
.end
