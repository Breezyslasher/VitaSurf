/*
 * Saved logins and form entries (VitaSurf).
 *
 * The file is AES-256-GCM under a key made from the console's own number, so
 * that a copy of the card, or of the file, tells nobody anything. That is no
 * defence against other homebrew on the console, which can ask for the same
 * number, and nothing here says it is. One that does not open, another
 * console's or a damaged one, is put aside, not written over.
 *
 * All of it is held while the browser runs: at the most some 250 KB.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/gcm.h>
#include <mbedtls/md.h>

#ifdef __vita__
#include <psp2/kernel/openpsid.h>
#include <psp2/kernel/rng.h>
#endif

#include "vita_logins.h"
#include "vita_platform.h"

#define LOGINS_MAX 200
#define REFUSED_MAX 200
#define ENTRIES_MAX 300
#define ENTRIES_EACH 8		/* kept for one field */
#define FILE_MAX (512 * 1024)
#define HEAD 32			/* the magic, the nonce and the tag */

static const char magic[4] = { 'V', 'S', 'L', '1' };

static struct vita_login logins[LOGINS_MAX];
static int nlogins;
static char *refused[REFUSED_MAX];
static int nrefused;
static struct entry {
	char *field, *value;
} entries[ENTRIES_MAX];		/* the latest first */
static int nentries;
static unsigned int uses;
static bool loaded;

/* ------------------------------------------------------------------------ */
/* The file                                                                  */

#ifdef __vita__
static bool console_number(unsigned char id[16])
{
	SceKernelOpenPsId psid;

	if (sceKernelGetOpenPsId(&psid) < 0) {
		return false;
	}
	memcpy(id, &psid, 16);
	return true;
}

static bool random_bytes(unsigned char *p, unsigned int n)
{
	return sceKernelGetRandomNumber(p, n) >= 0;
}
#else
/* the build machine's tests */
unsigned char vita_logins_test_id = 7;

static bool console_number(unsigned char id[16])
{
	memset(id, vita_logins_test_id, 16);
	return true;
}

static bool random_bytes(unsigned char *p, unsigned int n)
{
	FILE *f = fopen("/dev/urandom", "rb");
	bool ok = f != NULL && fread(p, 1, n, f) == n;

	if (f != NULL) {
		fclose(f);
	}
	return ok;
}
#endif

static bool file_key(mbedtls_gcm_context *gcm)
{
	static const char what[] = "VitaSurf saved logins 1";
	unsigned char key[32], in[sizeof(what) + 16];
	bool ok;

	memcpy(in, what, sizeof(what));
	if (!console_number(in + sizeof(what)) ||
	    mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), in,
		       sizeof(in), key) != 0) {
		return false;
	}
	ok = mbedtls_gcm_setkey(gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
	memset(key, 0, sizeof(key));
	return ok;
}

/* text being made or read, a field a tab and an entry a line */
struct text {
	char *p;
	size_t len, room;
	bool bad;
};

static void put(struct text *t, const char *s, char end)
{
	size_t need = strlen(s) * 2 + 1;

	if (t->bad) {
		return;
	}
	if (t->len + need > t->room) {
		size_t room = (t->len + need) * 2;
		char *p = room <= FILE_MAX * 2 ? malloc(room) : NULL;

		if (p == NULL) {
			t->bad = true;
			return;
		}
		if (t->p != NULL) {
			memcpy(p, t->p, t->len);
			memset(t->p, 0, t->room);
			free(t->p);
		}
		t->p = p;
		t->room = room;
	}
	for (; *s != '\0'; s++) {
		char c = *s == '\t' ? 't' : *s == '\n' ? 'n' :
				*s == '\\' ? '\\' : '\0';

		if (c != '\0') {
			t->p[t->len++] = '\\';
		}
		t->p[t->len++] = c != '\0' ? c : *s;
	}
	t->p[t->len++] = end;
}

/* the next field, undone in place, or NULL at the line's end; *last is
 * whether it was the line's last */
static char *take(char **at, char *end, bool *last)
{
	char *start = *at, *in = *at, *out = *at;

	while (in < end && *in != '\t' && *in != '\n') {
		if (*in == '\\' && in + 1 < end) {
			in++;
			*out++ = *in == 't' ? '\t' : *in == 'n' ? '\n' : *in;
			in++;
		} else {
			*out++ = *in++;
		}
	}
	if (in >= end) {
		return NULL;
	}
	*last = *in == '\n';
	*at = in + 1;
	*out = '\0';
	return start;
}

static void logins_save(void)
{
	struct text t = { NULL, 0, 0, false };
	mbedtls_gcm_context gcm;
	unsigned char head[HEAD], *sealed = NULL;
	char number[16];
	FILE *f;
	int i;
	bool ok = false;

	for (i = 0; i < nlogins; i++) {
		put(&t, "L", '\t');
		put(&t, logins[i].origin, '\t');
		put(&t, logins[i].user, '\t');
		put(&t, logins[i].password, '\t');
		snprintf(number, sizeof(number), "%u", logins[i].used);
		put(&t, number, '\n');
	}
	for (i = 0; i < nrefused; i++) {
		put(&t, "N", '\t');
		put(&t, refused[i], '\n');
	}
	for (i = 0; i < nentries; i++) {
		put(&t, "E", '\t');
		put(&t, entries[i].field, '\t');
		put(&t, entries[i].value, '\n');
	}
	if (t.bad || t.len == 0 || t.len > FILE_MAX) {
		if (t.len == 0 && !t.bad) {
			remove(VITASURF_LOGINS_PATH);
		}
		goto out;
	}
	mbedtls_gcm_init(&gcm);
	memcpy(head, magic, 4);
	sealed = malloc(t.len);
	ok = sealed != NULL && random_bytes(head + 4, 12) && file_key(&gcm) &&
		mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, t.len,
				head + 4, 12, head, 4,
				(const unsigned char *)t.p, sealed, 16,
				head + 16) == 0;
	mbedtls_gcm_free(&gcm);
	if (ok) {
		/* beside its name and moved over it, whole or not at all */
		f = fopen(VITASURF_LOGINS_PATH ".new", "wb");
		ok = f != NULL && fwrite(head, 1, HEAD, f) == HEAD &&
			fwrite(sealed, 1, t.len, f) == t.len;
		if (f != NULL && fclose(f) != 0) {
			ok = false;
		}
		if (ok) {
			remove(VITASURF_LOGINS_PATH);
			ok = rename(VITASURF_LOGINS_PATH ".new",
				    VITASURF_LOGINS_PATH) == 0;
		} else {
			remove(VITASURF_LOGINS_PATH ".new");
		}
	}
	if (!ok) {
		vita_log("logins: they could not be saved");
	}
out:
	if (t.p != NULL) {
		memset(t.p, 0, t.room);
	}
	free(t.p);
	free(sealed);
}

static char *copy(const char *s)
{
	size_t n = strlen(s);
	char *p = n < VITA_LOGIN_TEXT ? malloc(n + 1) : NULL;

	if (p != NULL) {
		memcpy(p, s, n + 1);
	}
	return p;
}

static void wipe(char *s)
{
	if (s != NULL) {
		memset(s, 0, strlen(s));
	}
	free(s);
}

static void login_free(struct vita_login *l)
{
	free(l->origin);
	free(l->user);
	wipe(l->password);
	memset(l, 0, sizeof(*l));
}

/** The lines of an opened file. */
static void logins_read(char *p, size_t len)
{
	char *at = p, *end = p + len;

	while (at < end) {
		char *field[5];
		int n = 0;
		bool last = false;

		while (!last) {
			char *s = take(&at, end, &last);

			if (s == NULL) {
				return;
			}
			if (n < 5) {
				field[n++] = s;
			}
		}
		if (n == 5 && field[0][0] == 'L' && nlogins < LOGINS_MAX) {
			struct vita_login *l = &logins[nlogins];

			l->origin = copy(field[1]);
			l->user = copy(field[2]);
			l->password = copy(field[3]);
			l->used = (unsigned int)strtoul(field[4], NULL, 10);
			if (l->origin == NULL || l->user == NULL ||
			    l->password == NULL) {
				login_free(l);
				continue;
			}
			if (l->used > uses) {
				uses = l->used;
			}
			nlogins++;
		} else if (n == 2 && field[0][0] == 'N' &&
			   nrefused < REFUSED_MAX) {
			refused[nrefused] = copy(field[1]);
			nrefused += refused[nrefused] != NULL;
		} else if (n == 3 && field[0][0] == 'E' &&
			   nentries < ENTRIES_MAX) {
			struct entry *e = &entries[nentries];

			e->field = copy(field[1]);
			e->value = copy(field[2]);
			if (e->field == NULL || e->value == NULL) {
				free(e->field);
				free(e->value);
				e->field = e->value = NULL;
				continue;
			}
			nentries++;
		}
	}
}

static void logins_load(void)
{
	mbedtls_gcm_context gcm;
	unsigned char *sealed = NULL, *plain = NULL;
	long len = 0;
	FILE *f;
	bool ok = false;

	if (loaded) {
		return;
	}
	loaded = true;
	f = fopen(VITASURF_LOGINS_PATH, "rb");
	if (f == NULL) {
		return;
	}
	if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > HEAD &&
	    len <= HEAD + FILE_MAX && fseek(f, 0, SEEK_SET) == 0) {
		sealed = malloc((size_t)len);
		plain = malloc((size_t)len);
		ok = sealed != NULL && plain != NULL &&
			fread(sealed, 1, (size_t)len, f) == (size_t)len &&
			memcmp(sealed, magic, 4) == 0;
	}
	fclose(f);
	if (ok) {
		mbedtls_gcm_init(&gcm);
		ok = file_key(&gcm) &&
			mbedtls_gcm_auth_decrypt(&gcm, (size_t)len - HEAD,
				sealed + 4, 12, sealed, 4, sealed + 16, 16,
				sealed + HEAD, plain) == 0;
		mbedtls_gcm_free(&gcm);
	}
	if (ok) {
		logins_read((char *)plain, (size_t)len - HEAD);
		memset(plain, 0, (size_t)len);
	} else {
		vita_log("logins: the file is not this console's, or is "
			 "damaged; it is kept as logins.old");
		remove(VITASURF_LOGINS_PATH ".old");
		rename(VITASURF_LOGINS_PATH, VITASURF_LOGINS_PATH ".old");
	}
	free(sealed);
	free(plain);
}

/* ------------------------------------------------------------------------ */
/* What is in it                                                             */

/** Move a login to the front, as the one used last. */
static void login_first(int i)
{
	struct vita_login l = logins[i];

	memmove(&logins[1], &logins[0], (size_t)i * sizeof(l));
	l.used = ++uses;
	logins[0] = l;
}

const struct vita_login *vita_login(int i)
{
	logins_load();
	return i >= 0 && i < nlogins ? &logins[i] : NULL;
}

const struct vita_login *vita_login_for(const char *origin, int i)
{
	int n;

	logins_load();
	for (n = 0; n < nlogins; n++) {
		if (strcmp(logins[n].origin, origin) == 0 && i-- == 0) {
			return &logins[n];
		}
	}
	return NULL;
}

bool vita_login_save(const char *origin, const char *user,
		     const char *password)
{
	struct vita_login l = { copy(origin), copy(user), copy(password), 0 };
	int i;

	logins_load();
	if (l.origin == NULL || l.user == NULL || l.password == NULL ||
	    origin[0] == '\0' || password[0] == '\0') {
		login_free(&l);
		return false;
	}
	for (i = 0; i < nlogins; i++) {
		if (strcmp(logins[i].origin, origin) == 0 &&
		    strcmp(logins[i].user, user) == 0) {
			break;
		}
	}
	if (i == LOGINS_MAX) {
		i--;	/* the one longest unused makes room */
	}
	if (i < nlogins) {
		login_free(&logins[i]);
	} else {
		nlogins++;
	}
	logins[i] = l;
	login_first(i);
	logins_save();
	return true;
}

void vita_login_used(const struct vita_login *login)
{
	int i = (int)(login - logins);

	if (i > 0 && i < nlogins) {
		login_first(i);
		logins_save();
	}
}

void vita_login_forget(int i)
{
	logins_load();
	if (i < 0 || i >= nlogins) {
		return;
	}
	login_free(&logins[i]);
	memmove(&logins[i], &logins[i + 1],
		(size_t)(--nlogins - i) * sizeof(logins[0]));
	memset(&logins[nlogins], 0, sizeof(logins[0]));
	logins_save();
}

void vita_login_refuse(const char *origin)
{
	if (vita_login_refused(origin)) {
		return;
	}
	if (nrefused == REFUSED_MAX) {
		free(refused[0]);
		memmove(&refused[0], &refused[1],
			(size_t)--nrefused * sizeof(refused[0]));
	}
	refused[nrefused] = copy(origin);
	if (refused[nrefused] != NULL) {
		nrefused++;
		logins_save();
	}
}

bool vita_login_refused(const char *origin)
{
	int i;

	logins_load();
	for (i = 0; i < nrefused; i++) {
		if (strcmp(refused[i], origin) == 0) {
			return true;
		}
	}
	return false;
}

void vita_entry_note(const char *field, const char *value)
{
	struct entry e;
	int i, same = 0;

	logins_load();
	if (field[0] == '\0' || value[0] == '\0') {
		return;
	}
	for (i = 0; i < nentries; i++) {
		if (strcmp(entries[i].field, field) != 0) {
			continue;
		}
		if (strcmp(entries[i].value, value) == 0) {
			if (same == 0) {
				return;		/* the latest already */
			}
			break;
		}
		if (++same == ENTRIES_EACH) {
			break;		/* that field's oldest makes room */
		}
	}
	e.field = copy(field);
	e.value = copy(value);
	if (e.field == NULL || e.value == NULL) {
		free(e.field);
		free(e.value);
		return;
	}
	if (i == ENTRIES_MAX) {
		i--;
	}
	if (i < nentries) {
		free(entries[i].field);
		free(entries[i].value);
	} else {
		nentries++;
	}
	memmove(&entries[1], &entries[0], (size_t)i * sizeof(e));
	entries[0] = e;
	logins_save();
}

const char *vita_entry(const char *field, int i)
{
	int n;

	logins_load();
	for (n = 0; n < nentries; n++) {
		if (strcmp(entries[n].field, field) == 0 && i-- == 0) {
			return entries[n].value;
		}
	}
	return NULL;
}

void vita_logins_clear(void)
{
	logins_load();
	while (nlogins > 0) {
		login_free(&logins[--nlogins]);
	}
	while (nrefused > 0) {
		free(refused[--nrefused]);
	}
	while (nentries > 0) {
		nentries--;
		free(entries[nentries].field);
		free(entries[nentries].value);
	}
	logins_save();
}

#ifndef __vita__
/* as at the browser's next start */
void vita_logins_test_restart(void);
void vita_logins_test_restart(void)
{
	while (nlogins > 0) {
		login_free(&logins[--nlogins]);
	}
	while (nrefused > 0) {
		free(refused[--nrefused]);
	}
	while (nentries > 0) {
		nentries--;
		free(entries[nentries].field);
		free(entries[nentries].value);
	}
	uses = 0;
	loaded = false;
}
#endif
