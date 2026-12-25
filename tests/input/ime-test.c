/*
 * The system keyboard's dialog (VitaSurf): what each kind of field asks of it,
 * what is made of its answer, and that no log has what was typed.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>

#include "vita_ime.h"

static SceImeDialogParam asked;
static char logged[4096];
static int bad;

void vita_log(const char *fmt, ...)
{
	size_t n = strlen(logged);
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(logged + n, sizeof(logged) - n, fmt, ap);
	va_end(ap);
}
void vita_log_flush(void) { }
void vita_surface_set_dialog(bool on) { (void)on; }
bool vita_confirm_is_circle(void) { return false; }
void sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *p) { (void)p; }
int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *p)
{ (void)p; return 0; }
void sceImeDialogParamInit(SceImeDialogParam *p) { memset(p, 0, sizeof(*p)); }
int sceImeDialogInit(const SceImeDialogParam *p) { asked = *p; return 0; }
SceCommonDialogStatus sceImeDialogGetStatus(void)
{ return SCE_COMMON_DIALOG_STATUS_FINISHED; }
int sceImeDialogGetResult(SceImeDialogResult *r)
{ r->button = SCE_IME_DIALOG_BUTTON_ENTER; return 0; }
int sceImeDialogTerm(void) { return 0; }

static void check(const char *name, bool ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", name);
	bad += !ok;
}

/** Open a keyboard, type into it and close it by its Enter. */
static const char *type(enum vita_ime_kind kind, bool lines, const char *text)
{
	static char out[256];
	size_t i;

	logged[0] = '\0';
	vita_ime_start_kind("Enter password", "", lines, kind);
	for (i = 0; i <= strlen(text); i++)
		asked.inputTextBuffer[i] = (unsigned char)text[i];
	memset(out, 'x', sizeof(out));
	if (vita_ime_poll(out, sizeof(out)) != VITA_IME_DONE)
		return "(cancelled)";
	return out;
}

int main(void)
{
	check("a password is what was typed",
			strcmp(type(VITA_IME_EXACT, false, "hunter2"),
			"hunter2") == 0);
	check("the keyboard suggests no words for one",
			(asked.option & SCE_IME_OPTION_NO_ASSISTANCE) != 0 &&
			asked.type == SCE_IME_TYPE_DEFAULT);
	check("what was typed is not in the log",
			strstr(logged, "hunter2") == NULL);
	check("a space that was typed is kept",
			strcmp(type(VITA_IME_EXACT, false, "two words "),
			"two words ") == 0);
	check("the Enter that ends a line is not of it",
			strcmp(type(VITA_IME_EXACT, false, "hunter2\n"),
			"hunter2") == 0);
	check("lines keep theirs",
			strcmp(type(VITA_IME_TEXT, true, "a\nb\n"),
			"a\nb\n") == 0);
	check("plain text has its suggestions",
			(asked.option & SCE_IME_OPTION_NO_ASSISTANCE) == 0);
	return bad != 0;
}
