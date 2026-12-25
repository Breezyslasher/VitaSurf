/* The store of saved logins and form entries (vita/platform/vita_logins.c),
 * through its file: run by logins-test.sh. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vita_logins.h"
#include "vita_platform.h"

extern unsigned char vita_logins_test_id;
void vita_logins_test_restart(void);

static int bad, logged;

void vita_log(const char *fmt, ...)
{
	(void)fmt;
	logged++;
}

static void check(bool ok, const char *what)
{
	printf("logins: %s %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

static bool is(const struct vita_login *l, const char *user, const char *pass)
{
	return l != NULL && strcmp(l->user, user) == 0 &&
		strcmp(l->password, pass) == 0;
}

static long file_has(const char *path, const char *text)
{
	static char buf[600000];
	FILE *f = fopen(path, "rb");
	size_t n, i, t = strlen(text);

	if (f == NULL) {
		return -1;
	}
	n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	for (i = 0; i + t <= n; i++) {
		if (memcmp(buf + i, text, t) == 0) {
			return 1;
		}
	}
	return 0;
}

int main(void)
{
	const char *a = "https://a.example", *b = "http://b.example:8080";
	char name[300];
	FILE *f;
	int i;

	check(vita_login(0) == NULL && vita_entry("email", 0) == NULL,
	      "nothing at first");
	check(vita_login_save(a, "ann", "p\tw\\1\n") &&
	      vita_login_save(a, "bob", "s\xc3\xa9same") &&
	      vita_login_save(b, "", "only"), "saved");
	check(!vita_login_save(a, "x", "") && !vita_login_save("", "x", "y"),
	      "none without a password or a site");
	vita_login_refuse("https://no.example");
	vita_entry_note("email", "ann@a.example");
	vita_entry_note("email", "bob@b.example");
	vita_entry_note("tel", "123");
	check(file_has(VITASURF_LOGINS_PATH, "ann") == 0 &&
	      file_has(VITASURF_LOGINS_PATH, "example") == 0 &&
	      file_has(VITASURF_LOGINS_PATH, "only") == 0,
	      "nothing of it to be read in the file");

	vita_logins_test_restart();
	check(is(vita_login_for(a, 0), "bob", "s\xc3\xa9same") &&
	      is(vita_login_for(a, 1), "ann", "p\tw\\1\n") &&
	      vita_login_for(a, 2) == NULL && is(vita_login(0), "", "only"),
	      "all of it after a restart, the last first");
	check(vita_login_refused("https://no.example") &&
	      !vita_login_refused(a), "and the site not to ask about");
	check(strcmp(vita_entry("email", 0), "bob@b.example") == 0 &&
	      strcmp(vita_entry("email", 1), "ann@a.example") == 0 &&
	      vita_entry("email", 2) == NULL && vita_entry("te", 0) == NULL,
	      "and the entries");
	check(vita_login_for("https://a.exampl", 0) == NULL &&
	      vita_login_for("http://a.example", 0) == NULL,
	      "for that site alone");

	vita_login_used(vita_login_for(a, 1));
	vita_login_save(a, "bob", "new");
	vita_login_used(vita_login_for(a, 1));
	vita_logins_test_restart();
	check(is(vita_login_for(a, 0), "ann", "p\tw\\1\n") &&
	      is(vita_login_for(a, 1), "bob", "new") &&
	      vita_login_for(a, 2) == NULL, "a new password for the old");
	vita_entry_note("email", "ann@a.example");
	check(strcmp(vita_entry("email", 0), "ann@a.example") == 0 &&
	      vita_entry("email", 2) == NULL, "an entry made again is one");
	for (i = 0; i < 12; i++) {
		snprintf(name, sizeof(name), "e%d", i);
		vita_entry_note("email", name);
	}
	check(strcmp(vita_entry("email", 0), "e11") == 0 &&
	      vita_entry("email", 7) != NULL && vita_entry("email", 8) == NULL &&
	      vita_entry("tel", 0) != NULL, "eight for a field");

	for (i = 0; i < 260; i++) {
		snprintf(name, sizeof(name), "https://%d.example", i);
		vita_login_save(name, "u", "p");
		vita_login_refuse(name);
		vita_entry_note(name, "v");
	}
	vita_logins_test_restart();
	for (i = 0; vita_login(i) != NULL; i++) {
		;
	}
	check(i == 200 && is(vita_login_for("https://259.example", 0), "u", "p") &&
	      vita_login_for(a, 0) == NULL &&
	      vita_login_refused("https://259.example") &&
	      !vita_login_refused("https://no.example"), "no more than there is room for");
	memset(name, 'x', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';
	check(!vita_login_save(a, name, "p") && !vita_login_save(a, "u", name),
	      "nor anything too long");
	vita_login_forget(0);
	check(vita_login(199) == NULL && vita_login(198) != NULL &&
	      vita_login_for("https://259.example", 0) == NULL, "one forgotten");

	/* another console's, and a damaged one */
	vita_logins_test_id = 8;
	vita_logins_test_restart();
	check(vita_login(0) == NULL && logged == 1 &&
	      file_has(VITASURF_LOGINS_PATH, "x") == -1 &&
	      file_has(VITASURF_LOGINS_PATH ".old", "VSL1") == 1,
	      "another console's is put aside");
	vita_login_save(a, "ann", "p");
	f = fopen(VITASURF_LOGINS_PATH, "r+b");
	fseek(f, 40, SEEK_SET);
	fputc('?', f);
	fclose(f);
	vita_logins_test_restart();
	check(vita_login(0) == NULL && logged == 2, "and one that was changed");
	vita_login_save(a, "ann", "p");
	vita_logins_clear();
	vita_logins_test_restart();
	check(vita_login(0) == NULL && file_has(VITASURF_LOGINS_PATH, "x") == -1 &&
	      logged == 2, "all of it forgotten, the file too");
	vita_logins_test_restart();
	return bad != 0;
}
