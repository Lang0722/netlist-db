* stat_args_user_function: a `.param` function hides `agauss`, and the call has no quotes
.param agauss(a,b,c)='a+b+c'
.param w=agauss(2k,1k,3k)
v1 1 0 1
r1 1 0 w
.op
.end
