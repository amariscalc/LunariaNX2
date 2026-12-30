.text
.global JNI_OnLoad
.type JNI_OnLoad,%function
JNI_OnLoad:
    mov w0, #6
    movk w0, #1, lsl #16
    ret
.size JNI_OnLoad, .-JNI_OnLoad
