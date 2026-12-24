.syntax unified
.thumb
.text

.global narm_entry
.type narm_entry, %function
.thumb_func
narm_entry:
    push    {r4-r7, lr}
    sub     sp, #4

    // Resolve NarmVideoApiV1 through NativeApiV1::get_interface.
    ldr     r7, [r10, #8]
    ldr     r7, [r7, #28]
    cbz     r7, interface_failed
    mov     r0, r10
    movs    r1, #4
    lsls    r1, r1, #8
    movs    r2, #1
    movs    r3, #0
    blx     r7
    cbz     r0, interface_failed
    mov     r4, r0

    // Data starts with a count followed by {function-slot, argument-offset}
    // records. All pointers are formed relative to r9 at runtime.
    mov     r5, r9
    ldr     r6, [r5]
    adds    r5, #4

command_loop:
    ldr     r2, [r5]
    ldr     r1, [r5, #4]
    adds    r5, #8
    add     r1, r9
    ldr     r7, [r4, r2]
    mov     r0, r10
    blx     r7
    cmp     r0, #0
    bmi     finished
    subs    r6, #1
    bne     command_loop

    // Keep the completed pattern visible for ten seconds.
    ldr     r7, [r10, #8]
    ldr     r7, [r7, #16]
    mov     r0, r10
    movs    r1, #4
    movw    r2, #360
    add     r2, r9
    movs    r3, #1
    blx     r7
    cmp     r0, #0
    bmi     finished

    movs    r0, #73
finished:
    add     sp, #4
    pop     {r4-r7, pc}

interface_failed:
    movs    r0, #1
    rsbs    r0, r0, #0
    b       finished
.size narm_entry, .-narm_entry
