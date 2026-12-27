/*
 * Kernel-side SVC bridge for the CDM module.
 *
 * Registers a priority-0 SCE_EXCP_SVC handler and answers a private SVC
 * from user space used to configure it.  The handler itself is in
 * svc_bridge_kernel.S; the module's code is never modified.
 */

#include <stdint.h>
#include <psp2/types.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/proc_event.h>
#include <psp2kern/kernel/threadmgr.h>
#include <taihen.h>

int module_get_export_func(SceUID pid, const char *modname, uint32_t libnid,
			   uint32_t funcnid, uintptr_t *func);

/* Keep in the order svc_bridge_kernel.S reads them. */
volatile uint32_t svc_bridge_cfg[6];

extern void SvcExceptionHandler_lvl0(void);

void _start() __attribute__((weak, alias("module_start")));

/* Called from the assembly handler when a candidate SVC matched; only
 * then is it worth asking the kernel. */
uint32_t svc_bridge_current_pid(void)
{
	return (uint32_t)ksceKernelGetProcessId();
}

static int bridge_process_gone(SceUID pid, SceProcEventInvokeParam1 *p, int a3)
{
	(void)p;
	(void)a3;
	if (svc_bridge_cfg[5] == (uint32_t)pid) {
		/* Disarm before clearing the rest; no other process can take
		 * the old range for ours. */
		svc_bridge_cfg[4] = 0;
		svc_bridge_cfg[2] = 0;
		svc_bridge_cfg[3] = 0;
		svc_bridge_cfg[5] = 0;
	}
	return 0;
}

static SceProcEventHandler bridge_proc_handler = {
	.size = sizeof(SceProcEventHandler),
	.exit = bridge_process_gone,
	.kill = bridge_process_gone,
};

int module_start(SceSize args, void *argp)
{
	int (*register_handler)(int kind, uint32_t priority, void *handler);
	int rc;

	(void)args;
	(void)argp;

	if (module_get_export_func(KERNEL_PID, "SceExcpmgr", TAI_ANY_LIBRARY,
				   0x03499636u,
				   (uintptr_t *)&register_handler) < 0)
		module_get_export_func(KERNEL_PID, "SceExcpmgr",
				       TAI_ANY_LIBRARY, 0x00063675u,
				       (uintptr_t *)&register_handler);
	if (register_handler == NULL)
		return SCE_KERNEL_START_FAILED;
	/* SCE_EXCP_SVC is 2, priority 0 uses the raw vector-entry ABI. */
	rc = register_handler(2, 0, (void *)&SvcExceptionHandler_lvl0);
	if (rc < 0)
		return SCE_KERNEL_START_FAILED;

	ksceKernelRegisterProcEventHandler("VitaSurfSvcBridge",
					   &bridge_proc_handler, 0);
	return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	/* The kernel has no call that takes an exception handler back, so
	 * the handler goes on being called: with the module gone, the next
	 * system call of any process would jump into freed memory. It stays
	 * until the console restarts. */
	return SCE_KERNEL_STOP_CANCEL;
}
