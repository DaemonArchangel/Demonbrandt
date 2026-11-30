// Three fixed worker slots, independent synthetic exception retry. Horizon AArch64 kernel frame ABI.
// No allocation, locks, or calls before capturing the interrupted registers.
.text
.balign 4
.global __libnx_exception_entry
.type __libnx_exception_entry,%function
__libnx_exception_entry:
    cbz x1, .Lbad
    // Match resume trap before reading FAR (trap FAR is not a guest address).
    ldr x4,[x1,#88]
    adrp x5,des_resume_trap
    add x5,x5,:lo12:des_resume_trap
    cmp x4,x5
    b.eq .Lresume
    // Fixed slots by exact fault address; unrelated faults are fatal.
    ldr x4,[x1,#112]
    adrp x5,des_guest_start
    ldr x5,[x5,:lo12:des_guest_start]
    sub x4,x4,x5
    tst x4,#0xfff
    b.ne .Lbad
    lsr x7,x4,#12
    cmp x7,#3
    b.hs .Lbad
    adrp x2,des_states
    add x2,x2,:lo12:des_states
    add x2,x2,x7,lsl #2
    ldar w3,[x2]
    cmp w3,#1
    b.ne .Lbad
    mov w3,#2
    stlr w3,[x2]
    adrp x2,des_saved
    add x2,x2,:lo12:des_saved
    add x2,x2,x7,lsl #10
    // Kernel frame: original x0-x8, LR/SP/PC/PSTATE/AFSR/ESR/FAR.
    ldp x3,x4,[x1,#0]
    stp x3,x4,[x2,#0]
    ldp x3,x4,[x1,#16]
    stp x3,x4,[x2,#16]
    ldp x3,x4,[x1,#32]
    stp x3,x4,[x2,#32]
    ldp x3,x4,[x1,#48]
    stp x3,x4,[x2,#48]
    ldp x3,x4,[x1,#64]
    stp x3,x4,[x2,#64]
    ldp x3,x4,[x1,#80]
    stp x3,x4,[x2,#80]
    ldp x3,x4,[x1,#96]
    stp x3,x4,[x2,#96]
    ldr x3,[x1,#112]
    str x3,[x2,#112]
    stp x9,x10,[x2,#128]
    stp x11,x12,[x2,#144]
    stp x13,x14,[x2,#160]
    stp x15,x16,[x2,#176]
    stp x17,x18,[x2,#192]
    stp x19,x20,[x2,#208]
    stp x21,x22,[x2,#224]
    stp x23,x24,[x2,#240]
    stp x25,x26,[x2,#256]
    stp x27,x28,[x2,#272]
    str x29,[x2,#288]
    add x6,x2,#304
    stp q0,q1,[x6,#0]
    stp q2,q3,[x6,#32]
    stp q4,q5,[x6,#64]
    stp q6,q7,[x6,#96]
    stp q8,q9,[x6,#128]
    stp q10,q11,[x6,#160]
    stp q12,q13,[x6,#192]
    stp q14,q15,[x6,#224]
    stp q16,q17,[x6,#256]
    stp q18,q19,[x6,#288]
    stp q20,q21,[x6,#320]
    stp q22,q23,[x6,#352]
    stp q24,q25,[x6,#384]
    stp q26,q27,[x6,#416]
    stp q28,q29,[x6,#448]
    stp q30,q31,[x6,#480]
    mrs x3,fpcr
    str x3,[x2,#816]
    mrs x3,fpsr
    str x3,[x2,#824]
    // Redirect to C++ on a private stack after the kernel releases the exception.
    adrp x3,des_stacks
    add x3,x3,:lo12:des_stacks
    add x3,x3,x7,lsl #16
    add x3,x3,#16,lsl #12
    str x3,[x1,#80]
    str x7,[x1,#0] // Dispatch argument, original x0 already saved.
    adrp x3,des_dispatch
    add x3,x3,:lo12:des_dispatch
    str x3,[x1,#88]
    mov w0,wzr
    b svcReturnFromException
.Lresume:
    ldr x7,[x1,#0] // resume trap receives slot in x0
    cmp x7,#3
    b.hs .Lbad
    adrp x2,des_states
    add x2,x2,:lo12:des_states
    add x2,x2,x7,lsl #2
    ldar w3,[x2]
    cmp w3,#2
    b.ne .Lbad
    mov x8,x2 // state address, kernel restores x8
    adrp x2,des_saved
    add x2,x2,:lo12:des_saved
    add x2,x2,x7,lsl #10
    // Restore original kernel frame, including original fault PC.
    ldp x3,x4,[x2,#0]
    stp x3,x4,[x1,#0]
    ldp x3,x4,[x2,#16]
    stp x3,x4,[x1,#16]
    ldp x3,x4,[x2,#32]
    stp x3,x4,[x1,#32]
    ldp x3,x4,[x2,#48]
    stp x3,x4,[x1,#48]
    ldp x3,x4,[x2,#64]
    stp x3,x4,[x1,#64]
    ldp x3,x4,[x2,#80]
    stp x3,x4,[x1,#80]
    // Only PSTATE is needed on resume; leave trap-specific diagnostic fields.
    ldr w3,[x2,#96]
    str w3,[x1,#96]
    ldp x9,x10,[x2,#128]
    ldp x11,x12,[x2,#144]
    ldp x13,x14,[x2,#160]
    ldp x15,x16,[x2,#176]
    ldp x17,x18,[x2,#192]
    ldp x19,x20,[x2,#208]
    ldp x21,x22,[x2,#224]
    ldp x23,x24,[x2,#240]
    ldp x25,x26,[x2,#256]
    ldp x27,x28,[x2,#272]
    ldr x29,[x2,#288]
    add x6,x2,#304
    ldp q0,q1,[x6,#0]
    ldp q2,q3,[x6,#32]
    ldp q4,q5,[x6,#64]
    ldp q6,q7,[x6,#96]
    ldp q8,q9,[x6,#128]
    ldp q10,q11,[x6,#160]
    ldp q12,q13,[x6,#192]
    ldp q14,q15,[x6,#224]
    ldp q16,q17,[x6,#256]
    ldp q18,q19,[x6,#288]
    ldp q20,q21,[x6,#320]
    ldp q22,q23,[x6,#352]
    ldp q24,q25,[x6,#384]
    ldp q26,q27,[x6,#416]
    ldp q28,q29,[x6,#448]
    ldp q30,q31,[x6,#480]
    ldr x3,[x2,#816]
    msr fpcr,x3
    ldr x3,[x2,#824]
    msr fpsr,x3
    stlr wzr,[x8] // slot reusable only after all saved registers were read
    mov w0,wzr
    b svcReturnFromException
.Lbad:
    mov w0,#0xf801
    b svcReturnFromException
.size __libnx_exception_entry,.-__libnx_exception_entry

.global des_resume_trap
.type des_resume_trap,%function
des_resume_trap:
    udf #0x4453
    b .
.size des_resume_trap,.-des_resume_trap

// x0 guest, x1 expected vectors+FP state, x2 result, w3 write flag.
// Outputs: 32 vectors, FPCR, FPSR, NZCV, x9/x17/x19/x28, loaded word.
.global des_trial
.type des_trial,%function
des_trial:
    sub sp,sp,#176
    stp q8,q9,[sp,#0]
    stp q10,q11,[sp,#32]
    stp q12,q13,[sp,#64]
    stp q14,q15,[sp,#96]
    stp x19,x28,[sp,#128]
    mrs x5,fpcr
    mrs x6,fpsr
    stp x5,x6,[sp,#144]
    add x7,x1,#512
    ldp x5,x6,[x7]
    msr fpcr,x5
    msr fpsr,x6
    ldp q0,q1,[x1,#0]
    ldp q2,q3,[x1,#32]
    ldp q4,q5,[x1,#64]
    ldp q6,q7,[x1,#96]
    ldp q8,q9,[x1,#128]
    ldp q10,q11,[x1,#160]
    ldp q12,q13,[x1,#192]
    ldp q14,q15,[x1,#224]
    ldp q16,q17,[x1,#256]
    ldp q18,q19,[x1,#288]
    ldp q20,q21,[x1,#320]
    ldp q22,q23,[x1,#352]
    ldp q24,q25,[x1,#384]
    ldp q26,q27,[x1,#416]
    ldp q28,q29,[x1,#448]
    ldp q30,q31,[x1,#480]
    mov x9,#0x1909
    mov x17,#0x1917
    mov x19,#0x1919
    mov x28,#0x1928
    mov w4,#0x4567
    cmp xzr,xzr
    cbnz w3,.Lwrite
.global des_read_pc
des_read_pc:
    ldr w4,[x0]
    b .Lcapture
.Lwrite:
.global des_write_pc
des_write_pc:
    str w4,[x0]
.Lcapture:
    stp q0,q1,[x2,#0]
    stp q2,q3,[x2,#32]
    stp q4,q5,[x2,#64]
    stp q6,q7,[x2,#96]
    stp q8,q9,[x2,#128]
    stp q10,q11,[x2,#160]
    stp q12,q13,[x2,#192]
    stp q14,q15,[x2,#224]
    stp q16,q17,[x2,#256]
    stp q18,q19,[x2,#288]
    stp q20,q21,[x2,#320]
    stp q22,q23,[x2,#352]
    stp q24,q25,[x2,#384]
    stp q26,q27,[x2,#416]
    stp q28,q29,[x2,#448]
    stp q30,q31,[x2,#480]
    mrs x5,fpcr
    mrs x6,fpsr
    add x7,x2,#512
    stp x5,x6,[x7]
    mrs x5,nzcv
    str x5,[x2,#528]
    stp x9,x17,[x7,#24]
    stp x19,x28,[x7,#40]
    str x4,[x2,#568]
    ldp x5,x6,[sp,#144]
    msr fpcr,x5
    msr fpsr,x6
    ldp x19,x28,[sp,#128]
    ldp q8,q9,[sp,#0]
    ldp q10,q11,[sp,#32]
    ldp q12,q13,[sp,#64]
    ldp q14,q15,[sp,#96]
    add sp,sp,#176
    ret
.size des_trial,.-des_trial
