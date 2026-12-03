* ut_compare_ops: each comparison operator, unquoted, with no spaces
.param a=1 b=2
.param lt=a<b?1k:2k
.param gt=a>b?1k:2k
.param le=a<=b?3k:4k
.param ge=a>=b?3k:4k
.param eq=a==b?5k:6k
.param ne=a!=b?5k:6k
v1 1 0 1
rlt 1 0 lt
rgt 1 0 gt
rle 1 0 le
rge 1 0 ge
req 1 0 eq
rne 1 0 ne
.op
.end
