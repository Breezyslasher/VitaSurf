#ifndef VPROC_TESTS_H
#define VPROC_TESTS_H

/* Runs the whole suite. log() prints one line; scratch_dir is a writable
 * directory for the passthrough tests (real files). Returns the number of
 * failed checks. */
int vproc_run_tests(void (*log)(const char *fmt, ...), const char *scratch_dir);

#endif
