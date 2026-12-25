/*
 * VitaSurf modal dialogs: a page's alert, confirm and prompt.
 *
 * Script stops until the user has answered, so the dialog is run from here,
 * a frame at a time, over the page as it was last drawn. The message and
 * the buttons are the system's, which has the console's own confirm and
 * cancel buttons; a prompt is the system's keyboard, with the message as its
 * title, or shown first where it is too long for one.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <string.h>

#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/message_dialog.h>

#include "vita_dialog.h"
#include "vita_ime.h"
#include "vita_platform.h"
#include "vita_sitetest.h"
#include "vita_surface.h"

/** the longest message that can be a keyboard's title, in bytes */
#define TITLE_MAX 90

/** Copy as much text as fits, cut between two characters. */
static void cut(char *out, size_t size, const char *text)
{
	size_t n = strlen(text);

	if (n >= size) {
		n = size - 1;
		while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) {
			n--;
		}
	}
	memcpy(out, text, n);
	out[n] = '\0';
}

/** What closed the dialog is not for the page: wait for it to be let go. */
static void buttons_up(void)
{
	SceCtrlData pad;
	int i;

	for (i = 0; i < 60; i++) {
		memset(&pad, 0, sizeof(pad));
		sceCtrlPeekBufferPositive(0, &pad, 1);
		if (pad.buttons == 0) {
			break;
		}
		vita_surface_dialog_frame();
	}
}

static bool message(const char *text, bool ask)
{
	/* read by the dialog for as long as it is up */
	static char msg[SCE_MSG_DIALOG_USER_MSG_SIZE];
	static SceMsgDialogUserMessageParam user;
	SceMsgDialogParam param;
	SceMsgDialogResult result;
	int ret;

	cut(msg, sizeof(msg), text);
	memset(&user, 0, sizeof(user));
	user.buttonType = ask ? SCE_MSG_DIALOG_BUTTON_TYPE_OK_CANCEL :
				SCE_MSG_DIALOG_BUTTON_TYPE_OK;
	user.msg = (const SceChar8 *)msg;
	sceMsgDialogParamInit(&param);
	param.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
	param.userMsgParam = &user;
	ret = sceMsgDialogInit(&param);
	if (ret < 0) {
		vita_log("dialog: sceMsgDialogInit failed: 0x%08x",
			 (unsigned int)ret);
		return false;
	}
	vita_surface_set_dialog(true);
	while (sceMsgDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING) {
		vita_surface_dialog_frame();
	}
	memset(&result, 0, sizeof(result));
	sceMsgDialogGetResult(&result);
	sceMsgDialogTerm();
	buttons_up();
	vita_surface_set_dialog(false);
	return result.buttonId == SCE_MSG_DIALOG_BUTTON_ID_OK;
}

static bool line(const char *title, const char *initial, char *out,
		 size_t outlen)
{
	enum vita_ime_status st;

	if (vita_ime_start(title, initial != NULL ? initial : "", false) != 0) {
		return false;
	}
	while ((st = vita_ime_poll(out, outlen)) == VITA_IME_RUNNING) {
		vita_surface_dialog_frame();
	}
	buttons_up();
	return st == VITA_IME_DONE;
}

/* exported interface documented in vita_dialog.h */
bool vita_dialog_ask(enum vita_dialog_kind kind, const char *text,
		     const char *initial, char *out, size_t outlen)
{
	/* one at a time, and none where nobody is there to answer it */
	if (vita_ime_running() || vita_sitetest_running(NULL, NULL)) {
		return false;
	}
	vita_log("dialog: %d: %.200s", (int)kind, text);
	vita_log_flush();
	if (kind != VITA_DIALOG_PROMPT) {
		return message(text, kind == VITA_DIALOG_CONFIRM);
	}
	if (strlen(text) > TITLE_MAX) {
		if (!message(text, true)) {
			return false;
		}
		text = "The page asks";
	} else {
		/* a title is one line */
		char title[TITLE_MAX + 1];
		char *p;

		strcpy(title, text);
		while ((p = strchr(title, '\n')) != NULL) {
			*p = ' ';
		}
		return line(title, initial, out, outlen);
	}
	return line(text, initial, out, outlen);
}
