// Save states: helpers of the resident part that need ARM instructions or coprocessor access. They run in irq mode
// with interrupts disabled, from saveStates_tick (saveState.c).

.cpu arm946e-s
.syntax unified

.text
.arm

// u32 rts_getDtcmRegion(void), u32 rts_getItcmRegion(void)
// Return the region registers of the DTCM and the ITCM (CP15 c9): base address and virtual size.
.global rts_getDtcmRegion
.hidden rts_getDtcmRegion
.type rts_getDtcmRegion, %function
rts_getDtcmRegion:
    mrc p15, 0, r0, c9, c1, 0
    bx lr

.global rts_getItcmRegion
.hidden rts_getItcmRegion
.type rts_getItcmRegion, %function
rts_getItcmRegion:
    mrc p15, 0, r0, c9, c1, 1
    bx lr

// void rts_saveBankedRegisters(rts_cpu_t* cpu)
// Stores spsr of irq mode and the banked registers of the other modes, in the order of rts_cpu_t (without irqSp).
.global rts_saveBankedRegisters
.hidden rts_saveBankedRegisters
.type rts_saveBankedRegisters, %function
rts_saveBankedRegisters:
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

// void rts_resume(const rts_cpu_t* cpu, u32 irqSp)
// Restores the banked registers of a loaded state and continues the interrupt of the save: with the irq stack of
// the state, the hook of the resident part pops the registers it pushed then and continues in OS_IrqHandler. Does not
// return.
.global rts_resume
.hidden rts_resume
.type rts_resume, %function
rts_resume:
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
    b resident_hookEpilogue

// void rts_flushData(const void* start, u32 size)
// Cleans and invalidates the data cache for the given memory, without touching the instruction cache: for the words
// that the arm9 shares with the arm7, which has no cache.
.global rts_flushData
.hidden rts_flushData
.type rts_flushData, %function
rts_flushData:
    add r1, r0, r1
    bic r0, r0, #31
1:
    mcr p15, 0, r0, c7, c14, 1  // clean and invalidate data cache line
    add r0, r0, #32
    cmp r0, r1
    blo 1b
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4  // drain write buffer
    bx lr

// void rts_flushAllCaches(void)
// Cleans and invalidates the whole data cache (4 KB, 4 ways of 32-byte lines) and invalidates the instruction cache,
// after a load rewrote code and data that the game and its DMA use.
.global rts_flushAllCaches
.hidden rts_flushAllCaches
.type rts_flushAllCaches, %function
rts_flushAllCaches:
    mov r1, #0
1:
    mov r0, #0
2:
    orr r2, r1, r0
    mcr p15, 0, r2, c7, c14, 2  // clean and invalidate data cache line by set/way
    add r0, r0, #32
    cmp r0, #0x400
    bne 2b
    adds r1, r1, #0x40000000
    bne 1b
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4  // drain write buffer
    mcr p15, 0, r0, c7, c5, 0   // invalidate instruction cache
    bx lr

.end
