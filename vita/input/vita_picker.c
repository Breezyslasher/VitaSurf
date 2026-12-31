/*
 * Choosing files for a page: <input type=file>.
 *
 * The console has no file chooser of its own for a homebrew to call, so
 * this walks its folders: first the ones that hold what a page is likely to
 * be given -- pictures, music, videos, downloads -- then the devices.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "libnsfb.h"
#include "vita_menu.h"
#include "vita_picker.h"
#include "vita_platform.h"

/** The most of a folder that is listed, and the most files chosen. */
#define PICKER_ENTRIES 2000
#define PICKER_CHOSEN 100
#define PICKER_PATH 512

struct entry {
	char *name;		/**< in the folder, or at the top a label */
	const char *path;	/**< at the top: the folder it is */
	bool dir;
	uint32_t kb;
};

/** Where to start, those of them there are. */
static const struct {
	const char *path;
	const char *label;
	bool own;		/**< only when browsing */
} places[] = {
	{ "ux0:/picture", "Pictures" },
	{ "ux0:/music", "Music" },
	{ "ux0:/video", "Videos" },
	{ "ux0:/data/VitaSurf/downloads", "Downloads" },
	{ "ux0:/data/VitaSurf/pictures", "Saved images" },
	{ "ux0:/data/VitaSurf", "VitaSurf's own folder", true },
	{ "ux0:", "Main storage" },
	{ "uma0:", "USB or second card" },
	{ "imc0:", "Internal memory" },
	{ "xmc0:", "Memory card" },
	{ "grw0:", "Game card storage" },
};
#define N_PLACES ((int) (sizeof(places) / sizeof(places[0])))

static struct entry entries[PICKER_ENTRIES];
static int n_entries;
static char folder[PICKER_PATH];	/**< shown now, or "" at the top */
static int depth;			/**< how far below a place it is */

static char *chosen[PICKER_CHOSEN];
static int n_chosen;

static char accepts[1024];
static bool several;
static bool browsing;			/**< for the user, not for a page */
static vita_picker_done done_cb;	/**< who asked, or NULL */
static void *done_pw;

static const struct {
	const char *end;
	const char *type;
} types[] = {
	{ "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" },
	{ "png", "image/png" }, { "gif", "image/gif" },
	{ "webp", "image/webp" }, { "bmp", "image/bmp" },
	{ "svg", "image/svg+xml" }, { "ico", "image/x-icon" },
	{ "avif", "image/avif" }, { "tif", "image/tiff" },
	{ "tiff", "image/tiff" }, { "heic", "image/heic" },
	{ "mp3", "audio/mpeg" }, { "m4a", "audio/x-m4a" },
	{ "aac", "audio/aac" }, { "ogg", "audio/ogg" },
	{ "opus", "audio/ogg" }, { "flac", "audio/flac" },
	{ "wav", "audio/wav" }, { "mp4", "video/mp4" },
	{ "m4v", "video/x-m4v" }, { "webm", "video/webm" },
	{ "mov", "video/quicktime" }, { "avi", "video/x-msvideo" },
	{ "mkv", "video/x-matroska" }, { "txt", "text/plain" },
	{ "log", "text/plain" }, { "html", "text/html" },
	{ "htm", "text/html" }, { "css", "text/css" },
	{ "csv", "text/csv" }, { "md", "text/markdown" },
	{ "ics", "text/calendar" }, { "vtt", "text/vtt" },
	{ "xml", "text/xml" }, { "js", "text/javascript" },
	{ "json", "application/json" }, { "pdf", "application/pdf" },
	{ "zip", "application/zip" }, { "gz", "application/gzip" },
	{ "epub", "application/epub+zip" }, { "rtf", "application/rtf" },
	{ "doc", "application/msword" },
	{ "docx", "application/vnd.openxmlformats-officedocument."
		"wordprocessingml.document" },
	{ "xls", "application/vnd.ms-excel" },
	{ "xlsx", "application/vnd.openxmlformats-officedocument."
		"spreadsheetml.sheet" },
	{ "ppt", "application/vnd.ms-powerpoint" },
	{ "pptx", "application/vnd.openxmlformats-officedocument."
		"presentationml.presentation" },
	{ "ttf", "font/ttf" }, { "otf", "font/otf" },
	{ "woff", "font/woff" }, { "woff2", "font/woff2" },
	{ "wasm", "application/wasm" },
};

/* exported interface documented in vita_picker.h */
const char *vita_picker_type(const char *name)
{
	const char *dot = strrchr(name, '.');
	size_t i;

	for (i = 0; dot != NULL && i < sizeof(types) / sizeof(types[0]); i++) {
		if (strcasecmp(dot + 1, types[i].end) == 0) {
			return types[i].type;
		}
	}
	return "";
}

/** Whether the page takes a file of this name. */
static bool accepted(const char *name)
{
	const char *type = vita_picker_type(name), *p = accepts;
	size_t len = strlen(name);
	bool any = false;

	while (*p != '\0') {
		size_t n;

		while (*p == ',' || isspace((unsigned char) *p)) {
			p++;
		}
		n = strcspn(p, ",");
		while (n > 0 && isspace((unsigned char) p[n - 1])) {
			n--;
		}
		if (n == 0) {
			continue;
		}
		any = true;
		if (*p == '.') {
			if (len >= n && strncasecmp(name + len - n, p, n) == 0) {
				return true;
			}
		} else if (n > 2 && p[n - 1] == '*' && p[n - 2] == '/') {
			/* image/ *, or anything at all */
			if ((n == 3 && p[0] == '*') ||
			    strncasecmp(type, p, n - 1) == 0) {
				return true;
			}
		} else if (strlen(type) == n && strncasecmp(type, p, n) == 0) {
			return true;
		}
		p += strcspn(p, ",");
	}
	return !any;
}

static void entries_free(void)
{
	int i;

	for (i = 0; i < n_entries; i++) {
		free(entries[i].name);
	}
	n_entries = 0;
}

static int entry_cmp(const void *a, const void *b)
{
	const struct entry *ea = a, *eb = b;

	if (ea->dir != eb->dir) {
		return ea->dir ? -1 : 1;
	}
	return strcasecmp(ea->name, eb->name);
}

/** List the places to start from. */
static void list_top(void)
{
	struct stat st;
	int i;

	entries_free();
	folder[0] = '\0';
	depth = 0;
	for (i = 0; i < N_PLACES; i++) {
		char path[PICKER_PATH];

		if (places[i].own && !browsing) {
			continue;
		}
		snprintf(path, sizeof(path), "%s/", places[i].path);
		if (stat(path, &st) != 0) {
			DIR *d = opendir(path);

			if (d == NULL) {
				continue;
			}
			closedir(d);
		}
		entries[n_entries].name = strdup(places[i].label);
		if (entries[n_entries].name == NULL) {
			return;
		}
		entries[n_entries].path = places[i].path;
		entries[n_entries].dir = true;
		n_entries++;
	}
}

/** List a folder: false, and nothing changed, if it cannot be read. */
static bool list_folder(const char *path)
{
	char full[PICKER_PATH + 256];
	struct dirent *e;
	DIR *d;

	/* a device is itself only with its slash */
	snprintf(full, sizeof(full), "%s/", path);
	d = opendir(full);

	if (d == NULL) {
		vita_log("picker: %s cannot be read", path);
		return false;
	}
	entries_free();
	if (path != folder) {
		snprintf(folder, sizeof(folder), "%s", path);
	}
	while (n_entries < PICKER_ENTRIES && (e = readdir(d)) != NULL) {
		struct entry *to = &entries[n_entries];
		uint64_t size;

		if (e->d_name[0] == '.') {
			continue;	/* itself, its own folder, the hidden */
		}
		if (snprintf(full, sizeof(full), "%s/%s", folder, e->d_name) >=
				PICKER_PATH) {
			continue;
		}
#ifdef __vita__
		/* what the folder says of each is here already: asking of
		 * every name in ux0:/ again rebooted the console (build 557,
		 * on about:files) */
		to->dir = (e->d_stat.st_mode & SCE_S_IFMT) == SCE_S_IFDIR;
		size = (uint64_t) e->d_stat.st_size;
#else
		{
			struct stat st;

			if (stat(full, &st) != 0) {
				continue;
			}
			to->dir = S_ISDIR(st.st_mode);
			size = (uint64_t) st.st_size;
		}
#endif
		if (!to->dir && !accepted(e->d_name)) {
			continue;
		}
		to->path = NULL;
		to->kb = (uint32_t) ((size + 1023) / 1024);
		to->name = strdup(e->d_name);
		if (to->name == NULL) {
			break;
		}
		n_entries++;
	}
	closedir(d);
	qsort(entries, (size_t) n_entries, sizeof(entries[0]), entry_cmp);
	return true;
}

static int chosen_find(const char *path)
{
	int i;

	for (i = 0; i < n_chosen; i++) {
		if (strcmp(chosen[i], path) == 0) {
			return i;
		}
	}
	return -1;
}

/** A row's file, whole. */
static void entry_path(int i, char *buf, size_t len)
{
	snprintf(buf, len, "%s/%s", folder, entries[i].name);
}

/* exported interface documented in vita_picker.h */
int vita_picker_length(void)
{
	return n_entries;
}

/* exported interface documented in vita_picker.h */
void vita_picker_label(int i, char *buf, size_t len)
{
	char path[PICKER_PATH + 256];
	const char *mark = "";
	size_t n;
	bool cut;

	if (i < 0 || i >= n_entries) {
		buf[0] = '\0';
		return;
	}
	n = strlen(entries[i].name);
	cut = n > 56;
	if (cut) {
		n = 53;
		while (n > 0 && ((unsigned char) entries[i].name[n] & 0xC0) ==
				0x80) {
			n--;
		}
	}
	if (entries[i].dir) {
		snprintf(buf, len, "%.*s%s%s", (int) n, entries[i].name,
			 cut ? "..." : "", folder[0] == '\0' ? "" : "/");
		return;
	}
	if (several) {
		entry_path(i, path, sizeof(path));
		mark = chosen_find(path) >= 0 ? "[x] " : "[  ] ";
	}
	if (entries[i].kb >= 1024) {
		snprintf(buf, len, "%s%.*s%s  (%u.%u MB)", mark, (int) n,
			 entries[i].name, cut ? "..." : "",
			 (unsigned) (entries[i].kb / 1024),
			 (unsigned) (entries[i].kb % 1024 * 10 / 1024));
	} else {
		snprintf(buf, len, "%s%.*s%s  (%u KB)", mark, (int) n,
			 entries[i].name, cut ? "..." : "",
			 (unsigned) entries[i].kb);
	}
}

/* exported interface documented in vita_picker.h */
void vita_picker_heading(char *buf, size_t len)
{
	size_t n = strlen(folder);

	if (n == 0 && browsing) {
		snprintf(buf, len, "Files");
	} else if (n_entries == 0 && browsing) {
		snprintf(buf, len, "%s%s: nothing in it", n > 40 ? "..." : "",
			 folder + (n > 40 ? n - 40 : 0));
	} else if (n == 0) {
		snprintf(buf, len, "%s", several ? "Choose files for the page" :
			 "Choose a file for the page");
	} else if (n_entries == 0) {
		snprintf(buf, len, "%s%s: nothing the page takes",
			 n > 40 ? "..." : "", folder + (n > 40 ? n - 40 : 0));
	} else {
		snprintf(buf, len, "%s%s", n > 50 ? "..." : "",
			 folder + (n > 50 ? n - 50 : 0));
	}
}

/* exported interface documented in vita_picker.h */
bool vita_picker_several(int *n)
{
	*n = n_chosen;
	return several;
}

/* exported interface documented in vita_picker.h */
enum vita_picker_result vita_picker_choose(int i)
{
	char path[PICKER_PATH + 256];
	int at;

	if (i < 0 || i >= n_entries) {
		return VITA_PICKER_NOTHING;
	}
	if (entries[i].path != NULL) {
		if (!list_folder(entries[i].path)) {
			return VITA_PICKER_NOTHING;
		}
		depth = 1;
		return VITA_PICKER_FOLDER;
	}
	entry_path(i, path, sizeof(path));
	if (!entries[i].dir && browsing) {
		while (n_chosen > 0) {
			free(chosen[--n_chosen]);
		}
	}
	if (entries[i].dir) {
		if (!list_folder(path)) {
			return VITA_PICKER_NOTHING;
		}
		depth++;
		return VITA_PICKER_FOLDER;
	}
	at = chosen_find(path);
	if (at >= 0) {
		free(chosen[at]);
		chosen[at] = chosen[--n_chosen];
	} else if (n_chosen < PICKER_CHOSEN) {
		chosen[n_chosen] = strdup(path);
		if (chosen[n_chosen] != NULL) {
			n_chosen++;
		}
	}
	return !several && n_chosen > 0 ? VITA_PICKER_DONE :
		VITA_PICKER_MARKED;
}

/* exported interface documented in vita_picker.h */
bool vita_picker_up(void)
{
	char *slash = strrchr(folder, '/');

	if (depth == 0) {
		return false;
	}
	if (--depth > 0 && slash != NULL) {
		*slash = '\0';
		if (list_folder(folder)) {
			return true;
		}
	}
	list_top();
	return true;
}

/* exported interface documented in vita_picker.h */
void vita_picker_finish(bool ok)
{
	vita_picker_done cb = done_cb;
	char *paths[PICKER_CHOSEN];
	int n = n_chosen, i;

	if (cb == NULL) {
		/* looked through by the user: the folder is kept for next
		 * time, and what is in it read again then */
		while (n_chosen > 0) {
			free(chosen[--n_chosen]);
		}
		entries_free();
		browsing = false;
		return;
	}
	/* a page may ask again as it is told */
	done_cb = NULL;
	memcpy(paths, chosen, sizeof(paths));
	n_chosen = 0;
	entries_free();
	cb(done_pw, paths, ok ? n : 0);
	for (i = 0; i < n; i++) {
		free(paths[i]);
	}
}

/* exported interface documented in vita_picker.h */
void vita_picker_browse(void)
{
	accepts[0] = '\0';
	several = false;
	browsing = true;
	if (folder[0] == '\0' || !list_folder(folder)) {
		list_top();
	}
}

/* exported interface documented in vita_picker.h */
bool vita_picker_file(char *buf, size_t len)
{
	if (n_chosen == 0) {
		return false;
	}
	snprintf(buf, len, "%s", chosen[0]);
	return true;
}

/* exported interface documented in vita_picker.h */
bool vita_picker_open(const char *accept, bool multiple,
		      vita_picker_done done, void *pw)
{
	if (done_cb != NULL || vita_menu_is_open()) {
		return false;
	}
	snprintf(accepts, sizeof(accepts), "%s", accept != NULL ? accept : "");
	several = multiple;
	browsing = false;
	/* where the last one was, or the first place there is */
	if (folder[0] == '\0' || !list_folder(folder)) {
		list_top();
	}
	done_cb = done;
	done_pw = pw;
	if (!vita_menu_open_files()) {
		done_cb = NULL;
		entries_free();
		return false;
	}
	return true;
}
