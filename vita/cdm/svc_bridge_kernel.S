/*
 * System call bridge for the CDM module on Vita.
 *
 * Some Linux ARM module code issues `svc #0` directly, with the Linux
 * syscall number in r7.  The Vita's kernel is not Linux; its supervisor
 * call exception is caught here and handed to a user-mode handler with the
 * full register context, so the module's own bytes are left as they came.
 *
 * The kernel handler runs at priority 0 for SCE_EXCP_SVC.  A user-mode
 * handler is called on the faulting thread's stack through
 * vitasurf_svc_bootstrap(); it changes the saved context and returns
 * through the second SVC in vitasurf_svc_bootstrap_return(), which puts
 * the modified context back into user mode.
 */

.arch armv7-a
.cpu cortex-a9
.fpu neon
.align 4
.syntax unified
.arm

.equ CTX_SP,       0x34
.equ CTX_PC,       0x3c
.equ CTX_VFP,      0x40
.equ CTX_SPSR,     0x140
.equ CTX_FPSCR,    0x144
.equ CTX_FPEXC,    0x148
.equ CTX_TYPE,     0x154
.equ CTX_SIZE,     0x158

.equ CFG_HANDLER,  0
.equ CFG_BOOTSTRAP, 4
.equ CFG_RETURN_SVC, 8
.equ CFG_LO,       12
.equ CFG_HI,       16
.equ CFG_PID,      20

.equ SVC_MAGIC,    0x56534643

.text

/*
 * Priority-0 SceExcpmgr exception handler node: two words that SceExcpmgr
 * uses for its linked list, then the raw handler code.
 */
.global SvcExceptionHandler_lvl0
.type SvcExceptionHandler_lvl0, %object
.align 2
SvcExceptionHandler_lvl0:
	.word 0
	.word 0

	/* Save the caller's registers and exception link register. */
	push {r0-r5, r12, lr}

	/* Only user-mode exceptions are ours. */
	mrs r2, SPSR
	and r3, r2, #0x1f
	cmp r3, #0x10
	bne next_handler

	/* Special supervisor call used by the user bridge to configure. */
	ldr r4, =SVC_MAGIC
	cmp r12, r4
	beq handle_config

	/* Find the faulting SVC instruction (hardware LR is after it). */
	tst r2, #0x20
	subeq r4, lr, #4
	subne r4, lr, #2
	bic r4, r4, #1

	/* Is it in the loaded module's range? */
	ldr r3, =svc_bridge_cfg
	ldr r2, [r3, #CFG_LO]
	cmp r4, r2
	blo check_return
	ldr r2, [r3, #CFG_HI]
	cmp r4, r2
	blo check_range_pid
	b check_return

check_range_pid:
	/* Do not handle a stale address range left by another process. */
	bl svc_bridge_current_pid
	ldr r3, =svc_bridge_cfg
	ldr r2, [r3, #CFG_PID]
	cmp r0, r2
	bne next_handler_reload_lr
	b handle_module

check_return:
	ldr r3, =svc_bridge_cfg
	ldr r2, [r3, #CFG_RETURN_SVC]
	cmp r4, r2
	bne next_handler
	bl svc_bridge_current_pid
	ldr r3, =svc_bridge_cfg
	ldr r2, [r3, #CFG_PID]
	cmp r0, r2
	bne next_handler_reload_lr
	b handle_return

next_handler_reload_lr:
	/* The call above used LR; put the exception return address back. */
	ldr lr, [sp, #28]
next_handler:
	/* Chain to the next priority-0 handler in SceExcpmgr's list. */
	ldr r2, SvcExceptionHandler_lvl0
	add r2, r2, #8
	str r2, [sp, #28]
	pop {r0-r5, r12, pc}

/*
 * Configure the bridge from a struct svc_bridge_config in user memory:
 *   r0 = pointer to six u32 fields (handler, bootstrap, return_svc,
 *        module_lo, module_hi, pid)
 * Called by vitasurf_svc_configure() with r12 = SVC_MAGIC.
 */
handle_config:
	cmp r0, #0
	beq config_fail
	tst r0, #3
	bne config_fail
	ldr r3, =svc_bridge_cfg
	ldr r2, [r0, #0]
	str r2, [r3, #CFG_HANDLER]
	ldr r2, [r0, #4]
	str r2, [r3, #CFG_BOOTSTRAP]
	ldr r2, [r0, #8]
	str r2, [r3, #CFG_RETURN_SVC]
	ldr r2, [r0, #12]
	str r2, [r3, #CFG_LO]
	ldr r2, [r0, #16]
	str r2, [r3, #CFG_HI]
	ldr r2, [r0, #20]
	str r2, [r3, #CFG_PID]
	mov r0, #0
	b config_return
config_fail:
	mvn r0, #0
config_return:
	/* Drop our saved words, build an exception-return frame, and
	 * resume the user instruction after this SVC. */
	add sp, sp, #32
	sub sp, sp, #8
	bic r2, lr, #1
	str r2, [sp]
	mrs r2, SPSR
	str r2, [sp, #4]
	clrex
	rfeia sp!

/* Full save of an interrupted module context, then call the user handler
 * in the same thread through the bootstrap. */
handle_module:
	pop {r0-r5, r12, lr}
	b save_and_upcall
handle_return:
	pop {r0-r5, r12, lr}
	b restore_from_user

save_and_upcall:
	sub sp, sp, #CTX_SIZE
	stmia sp, {r0-r12}
	add r5, sp, #CTX_SP
	stmia r5, {sp, lr}^
	add r5, #0xc
	vstmia r5!, {d0-d15}
	vstmia r5!, {d16-d31}
	mrs r0, SPSR
	vmrs r1, FPSCR
	vmrs r2, FPEXC
	stmia r5!, {r0-r2}
	mov r0, #2
	str r0, [sp, #CTX_TYPE]

	/* Context PC is the faulting SVC instruction itself. */
	mrs r1, SPSR
	tst r1, #0x20
	subeq lr, lr, #4
	subne lr, lr, #2
	bic lr, lr, #1
	str lr, [sp, #CTX_PC]

	/* Put a copy of the context on the faulting thread's stack, below
	 * its current SP, and give the handler that stack. */
	ldr r4, [sp, #CTX_SP]
	sub r4, r4, #CTX_SIZE
	bic r4, r4, #7
	mov r5, sp
	mov r6, r4
	mov r7, #(CTX_SIZE / 4)
1:
	ldr r2, [r5], #4
	str r2, [r6], #4
	subs r7, r7, #1
	bne 1b

	add sp, sp, #CTX_SIZE
	cps #0x1f
	mov sp, r4
	cps #0x13

	/* Return to the user bootstrap in ARM user mode with r0 = context
	 * and r1 = user handler. */
	ldr r3, =svc_bridge_cfg
	ldr r1, [r3, #CFG_HANDLER]
	ldr r2, [r3, #CFG_BOOTSTRAP]
	mov r0, r4
	sub sp, sp, #8
	str r2, [sp]
	mov r2, #0x10
	str r2, [sp, #4]
	clrex
	rfeia sp!

/* Restore the user context modified by the handler.  r0 points at it. */
restore_from_user:
	mov r4, r0
	cmp r4, #0
	beq restore_bad
	tst r4, #3
	bne restore_bad

	sub sp, sp, #8
	add r0, r4, #CTX_VFP
	vldmia r0!, {d0-d15}
	vldmia r0!, {d16-d31}
	add r0, r0, #4			/* skip saved SPSR */
	ldmia r0!, {r2, r3}		/* FPSCR, FPEXC */
	vmsr FPSCR, r2
	vmsr FPEXC, r3

	mov r12, r4
	ldmia r12!, {r0-r11}
	add r12, #4			/* r12 = &ctx.sp */
	ldmia r12, {sp, lr}^		/* user SP and LR */
	sub r12, #0x34
	ldr lr, [r12, #CTX_SPSR]
	str lr, [sp, #4]
	ldr lr, [r12, #CTX_PC]
	str lr, [sp]
	ldr r12, [r12, #0x30]
	clrex
	rfeia sp!

restore_bad:
	b restore_bad

.section .note.GNU-stack,"",%progbits
