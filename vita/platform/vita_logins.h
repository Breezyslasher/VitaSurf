/*
 * What the user lets the browser remember of forms (VitaSurf): logins, the
 * sites not to be asked about, and the entries of fields for a name, an
 * address and the like. One file on the card, encrypted for this console
 * alone; see vita_logins.c.
 */

#ifndef VITASURF_LOGINS_H
#define VITASURF_LOGINS_H

#include <stdbool.h>

/* the longest of anything kept, with its end */
#define VITA_LOGIN_TEXT 256

struct vita_login {
	char *origin;	/**< the site's, https://example.com */
	char *user;	/**< its name for the user, "" for none */
	char *password;
	unsigned int used;	/**< when last, by a count of uses */
};

/** The logins there are, the one used last first; NULL past the last. */
const struct vita_login *vita_login(int i);

/** A site's i-th login, in that order, or NULL. */
const struct vita_login *vita_login_for(const char *origin, int i);

/** Keep a login, in place of one of the same name there. */
bool vita_login_save(const char *origin, const char *user,
		     const char *password);

/** One was used: it is first from here on. */
void vita_login_used(const struct vita_login *login);

/** Forget the i-th login of vita_login. */
void vita_login_forget(int i);

/** Never ask about a site, and whether that was asked. */
void vita_login_refuse(const char *origin);
bool vita_login_refused(const char *origin);

/** Remember what was entered in a field for this, "email" say. */
void vita_entry_note(const char *field, const char *value);

/** The i-th entry kept for a field, the latest first, or NULL. */
const char *vita_entry(const char *field, int i);

/** Forget all of it, the file too. */
void vita_logins_clear(void);

#endif
