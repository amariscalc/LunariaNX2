.text
adcs x0,x1,x2
adcs w0,w1,w2
sbcs x0,x1,x2
sbcs w0,w1,w2
sdiv x0,x1,x2
sdiv w0,w1,w2
udiv x0,x1,x2
udiv w0,w1,w2
umulh x0,x1,x2
smulh x0,x1,x2
smaddl x0,w1,w2,x3
umsubl x0,w1,w2,x3
extr x0,x1,x2,#17
extr w0,w1,w2,#9
clz w0,w1
cls x0,x1
rbit w0,w1
rev x0,x1
rev16 w0,w1
rev32 x0,x1
eor w0,w1,w2,ror #12
ccmp x1,x2,#5,cs
ccmn w1,#9,#8,cc
ldrsb w0,[x1]
ldrsh w0,[x1,x2]
ldrsw x0,.+8
ldr q0,.+8
