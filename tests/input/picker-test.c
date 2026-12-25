/*
 * The file chooser's folders (VitaSurf), vita/input/vita_picker.c: what is
 * listed, in what order, for what a page accepts; into a folder and out;
 * one file and several. The menu that shows them is not here, and
 * "ux0:/picture" is a folder of the test's own.
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libnsfb.h"
#include "vita_menu.h"
#include "vita_picker.h"

static int bad, told = -1;
static char got[1024];

void vita_log(const char *fmt, ...) { (void) fmt; }
bool vita_menu_is_open(void) { return false; }
bool vita_menu_open_files(void) { return true; }

static void is(const char *what, const char *have, const char *want)
{
	bool ok = strcmp(have, want) == 0;

	bad += !ok;
	printf("%s: picker: %s%s%s%s%s\n", ok ? "PASS" : "FAIL", what,
	       ok ? "" : ": ", ok ? "" : have, ok ? "" : ", not ",
	       ok ? "" : want);
}

static void done(void *pw, char *const *paths, int n)
{
	int i;

	(void) pw;
	told = n;
	got[0] = '\0';
	for (i = 0; i < n; i++) {
		strcat(got, i > 0 ? " " : "");
		strcat(got, strrchr(paths[i], '/') + 1);
	}
}

static const char *rows(void)
{
	static char all[2048];
	char one[128];
	int i;

	vita_picker_heading(all, sizeof(all));
	for (i = 0; i < vita_picker_length(); i++) {
		vita_picker_label(i, one, sizeof(one));
		strcat(all, "|");
		strcat(all, one);
	}
	return all;
}

static void file(const char *path, int size)
{
	FILE *f = fopen(path, "wb");

	while (size-- > 0)
		fputc('x', f);
	fclose(f);
}

int main(int argc, char **argv)
{
	int n;

	if (argc < 2 || chdir(argv[1]) != 0)
		return 2;
	mkdir("ux0:", 0777);
	mkdir("ux0:/picture", 0777);
	mkdir("ux0:/picture/Camera", 0777);
	file("ux0:/picture/b.PNG", 100);
	file("ux0:/picture/A.jpg", 3 * 1024 * 1024 / 2);
	file("ux0:/picture/notes.txt", 0);
	file("ux0:/picture/.hidden.png", 9);
	file("ux0:/picture/Camera/c.jpeg", 2048);

	vita_picker_open("image/*", false, done, NULL);
	is("places there are", rows(),
	   "Choose a file for the page|Pictures|Main storage");
	vita_picker_choose(0);
	is("folders, then files the page takes", rows(),
	   "ux0:/picture|Camera/|A.jpg  (1.5 MB)|b.PNG  (1 KB)");
	vita_picker_choose(0);
	is("a folder in it", rows(), "ux0:/picture/Camera|c.jpeg  (2 KB)");
	vita_picker_up();
	is("and out of it", rows(),
	   "ux0:/picture|Camera/|A.jpg  (1.5 MB)|b.PNG  (1 KB)");
	is("one is the end of it", vita_picker_choose(2) == VITA_PICKER_DONE ?
	   "done" : "not", "done");
	vita_picker_finish(true);
	is("and is told", got, "b.PNG");

	vita_picker_open(" .TXT , application/pdf", true, done, NULL);
	is("where the last one was", rows(),
	   "ux0:/picture|Camera/|[  ] notes.txt  (0 KB)");
	is("several go on", vita_picker_choose(1) == VITA_PICKER_MARKED ?
	   "marked" : "not", "marked");
	is("marked", rows(), "ux0:/picture|Camera/|[x] notes.txt  (0 KB)");
	vita_picker_choose(1);
	vita_picker_several(&n);
	is("and not", n == 0 ? "none" : "some", "none");
	vita_picker_finish(false);
	is("given up", told == 0 ? "none" : "some", "none");

	vita_picker_open("", true, done, NULL);
	vita_picker_choose(1);
	vita_picker_choose(3);
	is("two of anything", rows(), "ux0:/picture|Camera/|"
	   "[x] A.jpg  (1.5 MB)|[  ] b.PNG  (1 KB)|[x] notes.txt  (0 KB)");
	vita_picker_finish(true);
	is("in the order chosen", got, "A.jpg notes.txt");

	vita_picker_open("*/*", false, done, NULL);
	vita_picker_up();
	is("up from a place is the places", rows(),
	   "Choose a file for the page|Pictures|Main storage");
	is("and there is no further", vita_picker_up() ? "up" : "no", "no");
	vita_picker_finish(false);
	is("types", vita_picker_type("X.JPEG"), "image/jpeg");
	is("and none", vita_picker_type("jpeg"), "");
	return bad != 0;
}
