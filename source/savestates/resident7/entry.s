// Save states of DSInGameMenu: entry points of the arm7 part (resident7), its header and the helpers that need ARM
// instructions. The arm7 is an ARMv4T: no blx, so the C code is ARM code as well.

.cpu arm7tdmi
.syntax unified

// Header (rts_arm7_header_t). It must be at the start of the blob, which is linked at address 0.
.section ".header", "ax"
.arm
.global rts7_header
.hidden rts7_header
rts7_header:
    .word rts7_entry            // entryOffset
    .word __blob_end            // totalSize
    .word 0                     // resident
// Must match sizeof(rts_arm7_header_t).
.if . - rts7_header != 12
.error "The header does not match rts_arm7_header_t"
.endif

// Called on every arm7 vblank by the C2 code of the marker cheat, which the cheat engine of Pico Loader runs from
// OSi_IrqVBlank: irq mode, interrupts disabled, lr = return into the cheat engine (Thumb).
rts7_entry:
    stmfd sp!, {r4-r11, lr}
    // rts7_tick runs on the stack of this blob, since the interrupt stack of the arm7 is small.
    mov r4, sp
    // The irq stack pointer with the pushed registers is part of a save state.
    str r4, rts7_irqSp
    ldr r0, stackTopOffset
1:
    add sp, pc, r0
    bl rts7_tick
    mov sp, r4
    // rts7_resume continues here with the irq stack pointer of a loaded state.
rts7_epilogue:
    ldmfd sp!, {r4-r11, lr}
    bx lr

stackTopOffset:
    .word rts7_stackTop - (1b + 8)

.global rts7_irqSp
.hidden rts7_irqSp
rts7_irqSp:
    .word 0

.text
.arm

// void rts7_saveBankedRegisters(rts_cpu_t* cpu)
// Stores spsr of irq mode and the banked registers of the other modes, in the order of rts_cpu_t (without irqSp).
.global rts7_saveBankedRegisters
.hidden rts7_saveBankedRegisters
.type rts7_saveBankedRegisters, %function
rts7_saveBankedRegisters:
    mrs r1, spsr
    str r1, [r0], #4
    mrs r2, cpsr
    bic r3, r2, #0x1F           // the mode bits are replaced below; interrupts stay disabled
    orr r1, r3, #0x1F           // sys
    msr cpsr_c, r1
    str sp, [r0], #4
    str lr, [r0], #4
    orr r1, r3, #0x13           // svc
    msr cpsr_c, r1
    str sp, [r0], #4
    str lr, [r0], #4
    mrs r1, spsr
    str r1, [r0], #4
    orr r1, r3, #0x17           // abt
    msr cpsr_c, r1
    str sp, [r0], #4
    str lr, [r0], #4
    mrs r1, spsr
    str r1, [r0], #4
    orr r1, r3, #0x1B           // und
    msr cpsr_c, r1
    str sp, [r0], #4
    str lr, [r0], #4
    mrs r1, spsr
    str r1, [r0], #4
    orr r1, r3, #0x11           // fiq
    msr cpsr_c, r1
    stmia r0!, {r8-r12}
    str sp, [r0], #4
    str lr, [r0], #4
    mrs r1, spsr
    str r1, [r0], #4
    msr cpsr_c, r2              // back to irq mode
    bx lr

// void rts7_resume(const rts_cpu_t* cpu, u32 irqSp)
// Restores the banked registers of a loaded state and returns from the vblank interrupt of the save: with the irq
// stack of the state, rts7_entry pops the registers it pushed then and returns into the cheat engine. Does not return.
.global rts7_resume
.hidden rts7_resume
.type rts7_resume, %function
rts7_resume:
    mrs r2, cpsr
    bic r3, r2, #0x1F
    ldr r4, [r0], #4
    msr spsr_fsxc, r4           // irq mode (the current mode)
    orr r4, r3, #0x1F           // sys
    msr cpsr_c, r4
    ldr sp, [r0], #4
    ldr lr, [r0], #4
    orr r4, r3, #0x13           // svc
    msr cpsr_c, r4
    ldr sp, [r0], #4
    ldr lr, [r0], #4
    ldr r5, [r0], #4
    msr spsr_fsxc, r5
    orr r4, r3, #0x17           // abt
    msr cpsr_c, r4
    ldr sp, [r0], #4
    ldr lr, [r0], #4
    ldr r5, [r0], #4
    msr spsr_fsxc, r5
    orr r4, r3, #0x1B           // und
    msr cpsr_c, r4
    ldr sp, [r0], #4
    ldr lr, [r0], #4
    ldr r5, [r0], #4
    msr spsr_fsxc, r5
    orr r4, r3, #0x11           // fiq: r8-r12 are banked, so only r0-r7 are used as temporaries
    msr cpsr_c, r4
    ldmia r0!, {r8-r12}
    ldr sp, [r0], #4
    ldr lr, [r0], #4
    ldr r5, [r0], #4
    msr spsr_fsxc, r5
    msr cpsr_c, r2              // back to irq mode
    mov sp, r1
    b rts7_epilogue

.section ".bss.rts7_stack", "aw", %nobits
.balign 8
    .space 1024
rts7_stackTop:

.end
