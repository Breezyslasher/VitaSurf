/*
 * When a login or an entry is kept, and when one is offered (VitaSurf).
 *
 * Every text a user gives a page comes through the browser's own keyboard, so
 * what the page's login form holds is looked at after each. It is a login that
 * was made once its form has gone, the page with it or not, and the page that
 * is then there does not ask for a password again, as one does that refused it.
 * Only then is the user asked. Nothing is filled that the user did not choose
 * from the list a field opens, so no page has a login it was not given.
 */

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <libnsfb.h>

#include "content/urldb.h"

#include "vita_autofill.h"
#include "vita_logins.h"
#include "vita_menu.h"
#include "vita_platform.h"

#define LOOK_US		1000000		/* between looks at the form */
#define SETTLE_US	2500000		/* for the page after it to show */
#define LOADING_US	20000000	/* the longest waited for its load */
#define KEEP_US		600000000	/* a login not made by then is not one */
#define OFFER_MAX	40

/* what vita_js_field answers */
enum { F_KIND, F_ORIGIN, F_USER, F_PASSWORD, F_ENTRY, F_COUNT };

/* the login the form now shown holds, until it is known to have been made */
static struct {
	bool on;
	char *f[F_COUNT];
	void *field;
	struct browser_window *bw;
	uint64_t since, next, gone_at;	/* since and gone_at 0 until known */
	bool asking;
} made;

/* the name last given where no password was asked for: some ask on the page
 * after */
static char *name_origin, *name_user;

/* what the list on the screen was opened for */
static struct {
	char *origin;		/* a login's, or NULL */
	void *field;
	struct browser_window *bw;
} offered;

static void fields_free(char **f)
{
	int i;

	for (i = 0; i < F_COUNT; i++) {
		if (f[i] != NULL) {
			memset(f[i], 0, strlen(f[i]));
			free(f[i]);
			f[i] = NULL;
		}
	}
}

static bool field_of(void *field, char **f)
{
	memset(f, 0, sizeof(*f) * F_COUNT);
	return vita_js_field(field, f) == F_COUNT;
}

static void made_forget(void)
{
	fields_free(made.f);
	if (made.field != NULL) {
		vita_input_field_drop(made.field);
	}
	memset(&made, 0, sizeof(made));
}

static bool wanted(void)
{
	return !vita_flag_saved(VITA_FLAG_NO_LOGINS);
}

/* a card's number, which is not kept whatever its field is called */
static bool like_a_card(const char *s)
{
	int digits = 0;

	for (; *s != '\0'; s++) {
		if (isdigit((unsigned char)*s)) {
			digits++;
		} else if (*s != ' ' && *s != '-') {
			return false;
		}
	}
	return digits >= 13 && digits <= 19;
}

void vita_autofill_entered(struct browser_window *bw, void *field,
			   const char *text)
{
	char *f[F_COUNT];

	if (!wanted() || urldb_is_private()) {
		made_forget();
		return;
	}
	if (field == NULL || !field_of(field, f)) {
		return;
	}
	if (f[F_ENTRY][0] != '\0' && text[0] != '\0' && !like_a_card(text)) {
		vita_entry_note(f[F_ENTRY], text);
	}
	if (f[F_PASSWORD][0] != '\0') {
		if (f[F_USER][0] == '\0' && name_origin != NULL &&
		    strcmp(name_origin, f[F_ORIGIN]) == 0) {
			free(f[F_USER]);
			f[F_USER] = strdup(name_user);
		}
		made_forget();
		if (f[F_USER] == NULL) {
			fields_free(f);
			return;
		}
		memcpy(made.f, f, sizeof(made.f));
		vita_input_field_hold(field);
		made.field = field;
		made.bw = bw;
		made.on = true;
		return;
	}
	if (strcmp(f[F_KIND], "user") == 0 && f[F_USER][0] != '\0') {
		free(name_origin);
		free(name_user);
		name_origin = strdup(f[F_ORIGIN]);
		name_user = strdup(f[F_USER]);
		if (name_origin == NULL || name_user == NULL) {
			free(name_origin);
			free(name_user);
			name_origin = name_user = NULL;
		}
	}
	fields_free(f);
}

static void offered_forget(void)
{
	free(offered.origin);
	if (offered.field != NULL) {
		vita_input_field_drop(offered.field);
	}
	memset(&offered, 0, sizeof(offered));
}

bool vita_autofill_offer(struct browser_window *bw, void *field)
{
	char *f[F_COUNT], *values[OFFER_MAX], *labels[OFFER_MAX];
	const struct vita_login *l;
	const char *e;
	bool login;
	int n = 0;

	offered_forget();
	if (!wanted() || field == NULL || !field_of(field, f)) {
		return false;
	}
	login = (strcmp(f[F_KIND], "user") == 0 ||
		 strcmp(f[F_KIND], "password") == 0) &&
		vita_login_for(f[F_ORIGIN], 0) != NULL;
	while (n < OFFER_MAX) {
		if (login) {
			l = vita_login_for(f[F_ORIGIN], n);
			if (l == NULL) {
				break;
			}
			values[n] = strdup(l->user);
			labels[n] = strdup(l->user[0] != '\0' ? "saved login" :
					   "saved password");
		} else {
			/* one that has its text is there to be changed */
			e = f[F_ENTRY][0] != '\0' && f[F_USER][0] == '\0' ?
				vita_entry(f[F_ENTRY], n) : NULL;
			if (e == NULL) {
				break;
			}
			values[n] = strdup(e);
			labels[n] = strdup("");
		}
		if (values[n] == NULL || labels[n] == NULL) {
			free(values[n]);
			free(labels[n]);
			break;
		}
		n++;
	}
	if (login && n > 0) {
		offered.origin = strdup(f[F_ORIGIN]);
		vita_input_field_hold(field);
		offered.field = field;
		offered.bw = bw;
	}
	fields_free(f);
	return n > 0 && vita_menu_suggest(values, labels, n);
}

bool vita_autofill_choose(const char *value)
{
	const struct vita_login *l = NULL;
	int i;

	if (offered.origin == NULL || value == NULL) {
		offered_forget();
		return false;
	}
	for (i = 0; (l = vita_login_for(offered.origin, i)) != NULL; i++) {
		if (strcmp(l->user, value) == 0) {
			break;
		}
	}
	if (l != NULL) {
		vita_js_fill(offered.field, l->user, l->password);
		vita_login_used(l);
		vita_autofill_entered(offered.bw, offered.field, "");
	}
	offered_forget();
	return true;
}

/** Whether the form made was in has gone, or been emptied. */
static bool form_gone(void)
{
	char *f[F_COUNT];
	bool gone = !field_of(made.field, f) || f[F_PASSWORD][0] == '\0';

	fields_free(f);
	return gone;
}

void vita_autofill_tick(struct browser_window *bw, bool busy, uint64_t now_us)
{
	const struct vita_login *l;
	const char *host;
	int i;

	if (!made.on || made.asking || bw != made.bw) {
		return;
	}
	if (made.since == 0) {
		made.since = now_us;
	}
	if (now_us - made.since > KEEP_US) {
		made_forget();
		return;
	}
	if (made.gone_at == 0) {
		if (now_us < made.next) {
			return;
		}
		made.next = now_us + LOOK_US;
		if (form_gone()) {
			made.gone_at = now_us;
		}
		return;
	}
	if (now_us - made.gone_at < SETTLE_US ||
	    (busy && now_us - made.gone_at < LOADING_US)) {
		return;
	}
	if (busy) {
		/* a page that never stops loading, or a menu left open */
		if (vita_menu_is_open()) {
			return;
		}
	}
	if (vita_js_asks_login(bw, made.f[F_ORIGIN]) ||
	    vita_login_refused(made.f[F_ORIGIN])) {
		made_forget();
		return;
	}
	for (i = 0; (l = vita_login_for(made.f[F_ORIGIN], i)) != NULL; i++) {
		if (strcmp(l->user, made.f[F_USER]) == 0 &&
		    strcmp(l->password, made.f[F_PASSWORD]) == 0) {
			vita_login_used(l);
			made_forget();
			return;
		}
	}
	host = strstr(made.f[F_ORIGIN], "://");
	made.asking = true;
	vita_menu_login_prompt(host != NULL ? host + 3 : made.f[F_ORIGIN]);
}

void vita_autofill_answer(int row)
{
	if (!made.asking) {
		return;
	}
	if (row == 0) {
		vita_login_save(made.f[F_ORIGIN], made.f[F_USER],
				made.f[F_PASSWORD]);
	} else if (row == 2) {
		vita_login_refuse(made.f[F_ORIGIN]);
	}
	made_forget();
}
