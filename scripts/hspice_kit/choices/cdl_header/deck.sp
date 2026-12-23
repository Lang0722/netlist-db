* cdl_header: the head of a CDL netlist: `.param` alone, a comment, and a `+` line
.PARAM

*.GLOBAL vdd!
+        gnd!

*.PIN vdd!
*+    gnd!
v1 a 0 1
r1 a 0 1k
.op
.end
