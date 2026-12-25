/* When a login is asked about, offered and filled (vita/input/vita_autofill.c),
 * over the real store and a page of this file's: run by logins-test.sh. */

#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <libnsfb.h>

#include "vita_autofill.h"
#include "vita_logins.h"
#include "vita_menu.h"
#include "vita_platform.h"

/* the page */
static struct page { const char *kind, *origin, *entry; char user[80], pass[80];
	bool gone, asks; } page;
static bool private_on, off, menu;
static int holds, asked, listed, bad;
static char prompt[80], list[400], filled[200];

bool urldb_is_private(void);
bool urldb_is_private(void) { return private_on; }
bool vita_flag_saved(enum vita_flag f) { return f == VITA_FLAG_NO_LOGINS && off; }
void vita_log(const char *fmt, ...) { (void)fmt; }
void vita_input_field_hold(void *f) { (void)f; holds++; }
void vita_input_field_drop(void *f) { (void)f; holds--; }
bool vita_menu_is_open(void) { return menu; }
void vita_menu_login_prompt(const char *host) { asked++; strcpy(prompt, host); }
bool vita_js_asks_login(struct browser_window *bw, const char *origin)
{
	(void)bw;
	return page.asks && strcmp(origin, page.origin) == 0;
}
int vita_js_field(void *field, char **out)
{
	(void)field;
	if (page.gone) return -1;
	out[0] = strdup(page.kind); out[1] = strdup(page.origin);
	out[2] = strdup(page.user); out[3] = strdup(page.pass);
	out[4] = strdup(page.entry);
	return 5;
}
void vita_js_fill(void *field, const char *user, const char *password)
{
	(void)field;
	snprintf(filled, sizeof(filled), "%s/%s", user, password);
	strcpy(page.user, user); strcpy(page.pass, password);
}
bool vita_menu_suggest(char **values, char **labels, int n)
{
	int i;

	listed++; list[0] = '\0';
	for (i = 0; i < n; i++) {
		strcat(list, values[i]); strcat(list, "("); strcat(list, labels[i]);
		strcat(list, ")"); free(values[i]); free(labels[i]);
	}
	return true;
}

#define A "https://a.example"
static struct browser_window *w1 = (void *)"1", *w2 = (void *)"2";
static void *field = "field";
static uint64_t now = 5000000;

static void show(const char *kind, const char *origin, const char *user,
		 const char *pass, const char *entry)
{
	memset(&page, 0, sizeof(page));
	page.kind = kind; page.origin = origin; page.entry = entry;
	strcpy(page.user, user); strcpy(page.pass, pass);
}
static void wait(int s, bool busy)
{
	for (s *= 60; s > 0; s--) vita_autofill_tick(w1, busy, now += 16667);
}
static void check(bool ok, const char *what)
{
	printf("autofill: %s %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

int main(void)
{
	show("password", A, "ann", "pw", "");
	check(!vita_autofill_offer(w1, field), "nothing to offer at first");
	vita_autofill_entered(w1, field, "pw");
	wait(30, false);
	check(asked == 0, "not asked while the form is there");
	page.gone = true;
	wait(2, false);
	check(asked == 0, "nor before the next page has shown");
	wait(10, true);
	check(asked == 0, "nor while it loads");
	wait(3, false);
	check(asked == 1 && strcmp(prompt, "a.example") == 0, "asked once the form has gone");
	wait(20, false);
	vita_autofill_answer(0);
	wait(20, false);
	check(asked == 1 && vita_login_for(A, 0) != NULL &&
	      strcmp(vita_login_for(A, 0)->password, "pw") == 0 && holds == 0, "once, and it is kept");

	show("password", A, "", "", "");
	check(vita_autofill_offer(w1, field) && strcmp(list, "ann(saved login)") == 0, "offered");
	check(!vita_autofill_choose(NULL) && filled[0] == '\0', "the keyboard is still there");
	vita_autofill_offer(w1, field);
	check(vita_autofill_choose("ann") && strcmp(filled, "ann/pw") == 0, "chosen, it is filled");
	page.gone = true; wait(10, false);
	check(asked == 1, "and not asked about again");

	show("password", A, "ann", "wrong", "");
	vita_autofill_entered(w1, field, "wrong");
	page.gone = true; page.asks = true; wait(10, false);
	check(asked == 1 && holds == 0, "a refused one is not asked about");

	show("password", A, "ann", "newer", "");
	vita_autofill_entered(w1, field, "newer");
	page.pass[0] = '\0'; wait(10, false);
	check(asked == 2, "a changed one is, its field emptied");
	vita_autofill_answer(1);
	check(strcmp(vita_login_for(A, 0)->password, "pw") == 0, "not now");

	show("user", "https://b.example", "kim", "", "");
	vita_autofill_entered(w1, field, "kim");
	show("password", "https://b.example", "", "two", "");
	vita_autofill_entered(w1, field, "two");
	page.gone = true;
	vita_autofill_tick(w2, false, now + 100000000);
	wait(5, false);
	vita_autofill_answer(0);
	check(asked == 3 && vita_login_for("https://b.example", 0) != NULL &&
	      strcmp(vita_login_for("https://b.example", 0)->user, "kim") == 0,
	      "a name asked for on the page before");

	show("password", "https://c.example", "x", "y", "");
	vita_autofill_entered(w1, field, "y");
	page.gone = true; wait(5, false);
	vita_autofill_answer(2);
	show("password", "https://c.example", "x", "y", "");
	vita_autofill_entered(w1, field, "y");
	page.gone = true; wait(5, false);
	check(asked == 4 && vita_login_for("https://c.example", 0) == NULL, "never for this site");

	private_on = true;
	show("password", "https://d.example", "x", "y", "email");
	vita_autofill_entered(w1, field, "y");
	page.gone = true; wait(5, false);
	private_on = false; off = true;
	show("password", A, "ann", "z", "");
	vita_autofill_entered(w1, field, "z");
	check(!vita_autofill_offer(w1, field), "none offered when it is off");
	page.gone = true; wait(5, false);
	off = false;
	check(asked == 4 && holds == 0, "nor kept, nor in a private session");

	show("entry", A, "me@x.example", "", "email");
	vita_autofill_entered(w1, field, "me@x.example");
	vita_autofill_entered(w1, field, "4111 1111 1111 1111");
	check(!vita_autofill_offer(w1, field), "a field with text opens the keyboard");
	show("entry", "https://e.example", "", "", "email");
	check(vita_autofill_offer(w1, field) && strcmp(list, "me@x.example()") == 0,
	      "an entry is offered to any site, a card's number is not kept");
	check(!vita_autofill_choose("me@x.example"), "and typed as from the keyboard");
	show("password", "https://f.example", "x", "y", "");
	vita_autofill_entered(w1, field, "y");
	wait(700, false); page.gone = true; wait(10, false);
	check(asked == 4 && holds == 0, "one never made is let go");
	vita_logins_clear();
	return bad != 0;
}
