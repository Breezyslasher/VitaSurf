/*
 * The ELF loader against modules with bytes changed: headers, the dynamic
 * section, symbols, hash tables, relocations. Each is refused or loaded; a
 * fault in the loader itself fails the test, one in the module's own code,
 * run by an initialiser or an ifunc a change made up, does not.
 *
 *   elf-fuzz MODULE [ROUNDS [SEED]]       (32-bit ARM, under qemu-arm)
 */
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include "cdm_log.h"
#include "elf_arm.h"

/* the module's code has been run: made up of what the change left, it may
 * have spoilt anything, the registers it should have kept first of all */
static volatile int code_ran;

/* nothing drains the log here, so the loader would wait for it each time */
void cdm_log(const char *fmt, ...)
{
	if (strstr(fmt, "running its initialisers") != NULL)
		code_ran = 1;
}

bool cdm_log_settle(unsigned int ms)
{
	(void)ms;
	return true;
}

extern char __executable_start[], etext[];
static sigjmp_buf back;
static volatile int in_loader;

static void on_fault(int sig, siginfo_t *si, void *uc)
{
	uintptr_t pc = ((ucontext_t *)uc)->uc_mcontext.arm_pc;
	uintptr_t lr = ((ucontext_t *)uc)->uc_mcontext.arm_lr;

	(void)sig;
	(void)si;
	in_loader = !code_ran && pc >= (uintptr_t)__executable_start && pc < (uintptr_t)etext;
	if (in_loader)
		fprintf(stderr, "fault at %p, pc %p lr %p\n", si->si_addr,
			(void *)pc, (void *)lr);
	siglongjmp(back, 1);
}

static int known(void)
{
	return 1;
}

static void *resolve(const char *name, void *ctx)
{
	(void)ctx;
	return strcmp(name, "known") == 0 ? (void *)known : NULL;
}

static uint32_t rnd;

static uint32_t next(void)
{
	rnd ^= rnd << 13;
	rnd ^= rnd >> 17;
	rnd ^= rnd << 5;
	return rnd;
}

int main(int argc, char **argv)
{
	static uint8_t good[1 << 20], file[1 << 20];
	char path[] = "/tmp/elf-fuzz-XXXXXX", err[200];
	int rounds = argc > 2 ? atoi(argv[2]) : 4000, fd = mkstemp(path);
	uint32_t seed = argc > 3 ? (uint32_t)atoi(argv[3]) : 1;
	int batch, bad = 0, loaded_n = 0;
	FILE *f = fopen(argv[1], "rb");
	size_t len = fread(good, 1, sizeof(good), f);
	struct sigaction sa;

	fclose(f);
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = on_fault;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	for (batch = 0; batch < rounds; batch += 200) {
		int st;
		pid_t pid = fork();

		if (pid == 0) {
			int r, ok = 0;

			for (r = batch; r < batch + 200; r++) {
				int n, k;

				rnd = (seed * 65537u + (uint32_t)r) * 2654435761u | 1u;
				memcpy(file, good, len);
				n = 1 + (int)(next() % 4);
				for (k = 0; k < n; k++) {
					/* one word in three of the headers, the
					 * rest anywhere; values that wrap, are
					 * close to right, or are random */
					size_t at = next() % 3 == 0 ?
						next() % 400 : next() % (len - 4);
					uint32_t v;

					at &= ~(size_t)3;
					memcpy(&v, file + at, 4);
					switch (next() % 5) {
					case 0: v = 0xffffffffu - next() % 64; break;
					case 1: v += next() % 0x4000; break;
					case 2: v = next(); break;
					case 3: v ^= 1u << (next() % 32); break;
					default: v = next() % 0x20000; break;
					}
					memcpy(file + at, &v, 4);
				}
				if (ftruncate(fd, 0) != 0 ||
				    pwrite(fd, file, next() % 20 == 0 ?
					   next() % len : len, 0) < 0)
					_exit(9);
				alarm(20);
				in_loader = code_ran = 0;
				if (sigsetjmp(back, 1) == 0) {
					struct elf_module *m = elf_load(path,
						resolve, NULL, err, sizeof(err));

					if (m != NULL) {
						ok++;
						elf_symbol(m, "answer");
						elf_symbol(m, "nothing");
						elf_unload(m);
					}
				} else if (in_loader) {
					fprintf(stderr, "round %d (seed %u)\n",
						r, (unsigned)seed);
					_exit(1);
				}
			}
			_exit(ok > 0 ? 0 : 3);
		}
		waitpid(pid, &st, 0);
		if (WIFSIGNALED(st) || WEXITSTATUS(st) == 1) {
			printf("FAIL rounds %d to %d: %s %d\n", batch, batch + 199,
			       WIFSIGNALED(st) ? "signal" : "a fault in the "
			       "loader, exit", WIFSIGNALED(st) ? WTERMSIG(st) : 1);
			bad++;
		} else if (WEXITSTATUS(st) == 0) {
			loaded_n++;
		}
	}
	unlink(path);
	printf("%s: %d changed modules, %d batches with some that still load\n",
	       bad ? "FAIL" : "PASS", rounds, loaded_n);
	return bad != 0;
}
