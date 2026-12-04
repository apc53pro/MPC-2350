.syntax unified
.thumb
.fpu fpv5-d16

.equ ARCH_PSP, 0
.equ ARCH_EXC_RETURN, 4
.equ ARCH_CONTROL, 8
.equ ARCH_PSPLIM, 12
.equ ARCH_R4_R11, 16
.equ ARCH_S16_S31, 48
.equ SWITCH_TIMESLICE, 1
.equ SWITCH_SVC, 4
.equ SWITCH_FAULT, 5

.equ FAULT_CFSR, 0
.equ FAULT_HFSR, 4
.equ FAULT_MMFAR, 8
.equ FAULT_BFAR, 12
.equ FAULT_PSP, 16
.equ FAULT_EXC_RETURN, 20

.equ SCB_CFSR, 0xe000ed28
.equ SIO_CPUID, 0xd0000000

// Every NARM API call passes through these handlers twice. Run them from
// SRAM (.time_critical is copied there at boot) so a running program's PSRAM
// code and data cannot evict them from the 16 KB XIP cache. Their literal
// pools stay in the same section.
.section .time_critical.narm_trampoline, "ax", %progbits

.global narm_arch_resume
.type narm_arch_resume, %function
.thumb_func
narm_arch_resume:
    // The hardware frame only preserves r0-r3/r12/lr/pc/xPSR (and s0-s15).
    // Dispatch overwrites the other registers with the process context, so
    // preserve the firmware's complete AAPCS callee-saved state on MSP first.
    // FPSCR is saved too: a process could otherwise leave its rounding or
    // flush-to-zero mode behind in firmware float code.
    push {r4-r11, r12, lr}
    vpush {s16-s31}
    vmrs r1, fpscr
    push {r1, r2}
    svc #0
    pop {r1, r2}
    vmsr fpscr, r1
    vpop {s16-s31}
    ldr r1, =narm_arch_switch_reason
    ldr r0, [r1]
    pop {r4-r11, r12, pc}
.size narm_arch_resume, .-narm_arch_resume

.global narm_arch_svcall_handler
.type narm_arch_svcall_handler, %function
.thumb_func
narm_arch_svcall_handler:
    tst lr, #4
    bne .Lnarm_svc_from_process

    // Firmware -> process: remember how to return to narm_arch_resume, then
    // load the process registers from firmware memory.
    ldr r0, =narm_arch_firmware_exc_return
    str lr, [r0]
    mrs r1, control
    ldr r0, =narm_arch_firmware_control
    str r1, [r0]
    ldr r0, =narm_arch_current_context
    ldr r0, [r0]
    cbnz r0, .Lnarm_dispatch_context_ok
    b.w .Lnarm_bad_context
.Lnarm_dispatch_context_ok:
    ldr r1, [r0, #ARCH_PSP]
    ldr r2, [r0, #ARCH_EXC_RETURN]
    ldr r3, [r0, #ARCH_PSPLIM]
    msr psplim, r3
    msr psp, r1
    add r3, r0, #ARCH_R4_R11
    ldmia r3, {r4-r11}
    tst r2, #0x10
    bne .Lnarm_clear_fp
    add r3, r0, #ARCH_S16_S31
    vldmia r3, {s16-s31}
    b .Lnarm_set_control
.Lnarm_clear_fp:
    // This context has no FP state yet, so the core will not unstack any FP
    // registers. Zero them rather than handing the process the values the
    // firmware or another process left there.
    ldr r3, =narm_arch_zero_words
    vldmia r3, {s0-s31}
    movs r3, #0
    vmsr fpscr, r3
.Lnarm_set_control:
    // CONTROL.nPRIV comes from the saved context: 1 for NARM processes, 0
    // only for the boot-time scheduler probe.
    ldr r3, [r0, #ARCH_CONTROL]
    orr r3, r3, #2
    msr control, r3
    isb
    mov lr, r2
    bx lr

.Lnarm_svc_from_process:
    movs r1, #SWITCH_SVC
    ldr r2, =narm_arch_switch_reason
    str r1, [r2]
    b .Lnarm_save_common

.global narm_arch_pendsv_handler
.type narm_arch_pendsv_handler, %function
.thumb_func
narm_arch_pendsv_handler:
    // A PendSV taken from MSP is a stale timer request that arrived while the
    // firmware itself was running; there is nothing to preempt.
    tst lr, #4
    beq .Lnarm_exception_return
    ldr r0, =narm_arch_current_context
    ldr r0, [r0]
    cbnz r0, .Lnarm_pendsv_context_ok
    b.w .Lnarm_exception_return
.Lnarm_pendsv_context_ok:
    // Only process code runs on PSP: every firmware service executes on MSP
    // after the SVC gate has switched away. Any PSP context is preemptible.
    movs r1, #SWITCH_TIMESLICE
    ldr r2, =narm_arch_switch_reason
    str r1, [r2]

.Lnarm_save_common:
    // Save into firmware memory, never onto the process stack: a process can
    // point PSP at any address it can write, and privileged stores there
    // could reach memory outside its MPU regions.
    ldr r0, =narm_arch_current_context
    ldr r0, [r0]
    cbnz r0, .Lnarm_save_context_ok
    b.w .Lnarm_bad_context
.Lnarm_save_context_ok:
    mrs r1, psp
    str r1, [r0, #ARCH_PSP]
    str lr, [r0, #ARCH_EXC_RETURN]
    add r2, r0, #ARCH_R4_R11
    stmia r2, {r4-r11}
    tst lr, #0x10
    bne .Lnarm_no_fp_save
    add r2, r0, #ARCH_S16_S31
    vstmia r2, {s16-s31}
.Lnarm_no_fp_save:
    mrs r2, control
    str r2, [r0, #ARCH_CONTROL]
    mrs r2, psplim
    str r2, [r0, #ARCH_PSPLIM]

.Lnarm_return_to_firmware:
    // Restore the firmware's CONTROL and return through the MSP frame pushed
    // by "svc #0" in narm_arch_resume.
    ldr r2, =narm_arch_firmware_control
    ldr r2, [r2]
    bic r2, r2, #2
    msr control, r2
    isb
    ldr r2, =narm_arch_firmware_exc_return
    ldr lr, [r2]
    bx lr

.Lnarm_exception_return:
    bx lr
.Lnarm_bad_context:
    udf #0
.size narm_arch_svcall_handler, .-narm_arch_svcall_handler
.size narm_arch_pendsv_handler, .-narm_arch_pendsv_handler

// Every fault escalates here (MemManage, BusFault and UsageFault are left
// disabled). A fault taken from unprivileged Thread code on PSP while a
// process is scheduled on Core 0 belongs to that process: record the fault
// registers and return to the scheduler, which terminates only that process.
// Anything else is a firmware fault and goes to the chained handler with LR
// (EXC_RETURN) intact.
.global narm_arch_hardfault_handler
.type narm_arch_hardfault_handler, %function
.thumb_func
narm_arch_hardfault_handler:
    tst lr, #8                  // EXC_RETURN.Mode: return to Thread
    beq .Lnarm_fault_chain
    tst lr, #4                  // EXC_RETURN.SPSEL: PSP
    beq .Lnarm_fault_chain
    mrs r0, control
    tst r0, #1                  // CONTROL.nPRIV: unprivileged
    beq .Lnarm_fault_chain
    ldr r0, =SIO_CPUID
    ldr r0, [r0]
    cbnz r0, .Lnarm_fault_chain // Processes only run on Core 0.
    ldr r0, =narm_arch_current_context
    ldr r0, [r0]
    cbz r0, .Lnarm_fault_chain

    ldr r1, =narm_arch_fault_info
    ldr r2, =SCB_CFSR
    ldr r3, [r2, #12]           // MMFAR
    str r3, [r1, #FAULT_MMFAR]
    ldr r3, [r2, #16]           // BFAR
    str r3, [r1, #FAULT_BFAR]
    ldr r3, [r2, #4]            // HFSR
    str r3, [r1, #FAULT_HFSR]
    str r3, [r2, #4]            // write-one-to-clear
    ldr r3, [r2]                // CFSR
    str r3, [r1, #FAULT_CFSR]
    str r3, [r2]                // write-one-to-clear
    mrs r3, psp
    str r3, [r1, #FAULT_PSP]
    str lr, [r1, #FAULT_EXC_RETURN]
    movs r3, #SWITCH_FAULT
    ldr r2, =narm_arch_switch_reason
    str r3, [r2]
    dsb
    // The process never resumes, so its registers are not saved.
    b .Lnarm_return_to_firmware

.Lnarm_fault_chain:
    ldr r0, =narm_arch_chained_hardfault
    ldr r0, [r0]
    bx r0
.size narm_arch_hardfault_handler, .-narm_arch_hardfault_handler

// The boot-time probe runs once and can stay in flash.
.text

// Bounded boot-time probe: changes both integer and FP callee-saved state,
// then stays in its loop long enough for two 5 ms timer interrupts. If the
// timer fails, the loop still completes and returns through the task-return
// gate, allowing the firmware to report a failed self-test.
.global narm_arch_probe_entry
.type narm_arch_probe_entry, %function
.thumb_func
narm_arch_probe_entry:
    movs r4, #0x44
    movs r5, #0x55
    movs r6, #0x66
    movs r7, #0x77
    mov.w r8, #0x88
    mov.w r9, #0x99
    mov.w r10, #0xaa
    mov.w r11, #0xbb
    mov.w r1, #0x3f800000
    vmov s0, r1
    vmov s16, r1
    vmov s31, r1
    mov.w r0, #0x01000000
.Lnarm_probe_loop:
    subs r0, r0, #1
    bne .Lnarm_probe_loop
    movs r0, #0
    bx lr
.global narm_arch_probe_end
narm_arch_probe_end:
.size narm_arch_probe_entry, .-narm_arch_probe_entry

// Loaded on every resume of a program that has not used the FPU yet, so it
// lives in SRAM (.data) rather than flash.
.section .data.narm_arch_zero_words, "aw", %progbits
.balign 4
narm_arch_zero_words:
    .space 128

// The gate page is the only firmware memory a process can execute. It holds
// nothing but these stubs and is padded to whole 32-byte MPU granules, so its
// region exposes no neighbouring firmware code or data. It lives in SRAM with
// the other .time_critical code and is mapped read-only + executable.
.section .time_critical.narm_gate, "ax", %progbits
.balign 32
.global narm_gate_begin
narm_gate_begin:
.irp index, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
    svc #\index
    bx lr
.endr
.balign 32
.global narm_gate_end
narm_gate_end:
