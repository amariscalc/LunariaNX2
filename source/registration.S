// Standalone, position independent guest used by the JNI registration test.
// x0 = JavaVM*, x1 = reserved. Register the static probe/Run.scale(J)J.
.text
.p2align 2
entry:
    b register
    b roundtrip
register:
    stp x29, x30, [sp, #-64]!
    mov x29, sp
    ldr x8, [x0]
    ldr x8, [x8, #48]
    add x1, sp, #16
    mov w2, #6
    movk w2, #1, lsl #16
    blr x8
    cbnz w0, failed
    ldr x0, [sp, #16]
    ldr x8, [x0]
    ldr x8, [x8, #48]
    adr x1, class_name
    blr x8
    cbz x0, failed
    mov x1, x0
    adr x9, method_name
    adr x10, signature
    stp x9, x10, [sp, #24]
    adr x9, scale
    str x9, [sp, #40]
    add x2, sp, #24
    mov w3, #1
    ldr x0, [sp, #16]
    ldr x8, [x0]
    ldr x8, [x8, #1720] // JNIEnv.RegisterNatives (215)
    blr x8
    cbnz w0, failed
    mov w0, #6
    movk w0, #1, lsl #16
    b finish
failed:
    mov w0, #-1
finish:
    ldp x29, x30, [sp], #64
    ret
scale:
    ldr x9, mask
    eor x0, x2, x9
    ret
.p2align 3
mask: .quad 0x1122334455667788
class_name: .asciz "probe/Run"
method_name: .asciz "scale"
signature: .asciz "(J)J"

.p2align 2
// Enter Java through JNIEnv, return through a registered native on this CPU.
roundtrip:
    stp x29, x30, [sp, #-48]!
    str x19, [sp, #32]
    str x0, [sp, #16]
    str x1, [sp, #24]
    ldr x8, [x0]
    ldr x8, [x8, #904] // GetStaticMethodID
    adr x2, java_name
    adr x3, java_sig
    blr x8
    mov x2, x0
    ldp x0, x1, [sp, #16]
    ldr x8, [x0]
    ldr x8, [x8, #1072] // CallStaticLongMethodA
    mov x3, xzr
    mov x19, #417
    blr x8
    cmp x19, #417
    b.eq restored
    mov x0, xzr
restored:
    ldr x19, [sp, #32]
    ldp x29, x30, [sp], #48
    ret
java_name: .asciz "callNative"
java_sig: .asciz "()J"
