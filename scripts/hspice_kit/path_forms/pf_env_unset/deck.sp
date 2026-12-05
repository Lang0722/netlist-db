* pf_env_unset: an .include path with $name where no variable and no folder of that name exists
.param b=2k
.include '$pf_unset_var/pf_inc.inc'
v1 1 0 1
rb 1 0 b
.op
.end
