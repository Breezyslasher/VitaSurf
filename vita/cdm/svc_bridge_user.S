/*
 * User-mode half of the CDM system call bridge on Vita.
 *
 * vitasurf_svc_bootstrap is entered by the SVC exception handler in
 * ARM user mode with r0 = a copy of the interrupted register context and
 * r1 = the C handler.  The handler edits the context and returns; the
 * second svc #0 asks the kernel bridge to restore that context and resume
 * the interrupted module at the instruction after its original svc #0.
 */

.arch armv7-a
.cpu cortex-a9
.fpu neon
.align 4
.syntax unified
.arm
.text

.global vitasurf_svc_bootstrap
.type vitasurf_svc_bootstrap, %function
vitasurf_svc_bootstrap:
	mov r4, r0
	blx r1
	mov r0, r4
.global vitasurf_svc_bootstrap_return
vitasurf_svc_bootstrap_return:
	svc #0
	b .

.thumb
.align 2
.thumb_func
.global vitasurf_svc_configure
/* int vitasurf_svc_configure(const struct svc_bridge_config *cfg) */
vitasurf_svc_configure:
	push {r4-r11, lr}
	movw r12, #0x4643
	movt r12, #0x5653
	svc #0
	pop {r4-r11, pc}

.section .note.GNU-stack,"",%progbits
