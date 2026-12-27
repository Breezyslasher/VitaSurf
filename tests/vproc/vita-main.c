/* Vita runner for the vproc test suite. Results go to the system log
 * (sceClibPrintf, readable with a log plugin) and to
 * ux0:data/vproc_test/results.txt. Exits when done. */
#include "vproc_tests.h"

#include <stdarg.h>
#include <stdio.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#define DIR_ "ux0:data/vproc_test"

static FILE *g_out;

static void say(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    sceClibPrintf("vproc: %s\n", line);
    if (g_out) { fprintf(g_out, "%s\n", line); fflush(g_out); }
}

int main(void)
{
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(DIR_, 0777);
    g_out = fopen(DIR_ "/results.txt", "w");
    int fails = vproc_run_tests(say, DIR_);
    say(fails ? "SOME TESTS FAILED" : "ALL TESTS PASSED");
    if (g_out) fclose(g_out);
    sceKernelExitProcess(0);
    return 0;
}
