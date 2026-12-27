#!/bin/sh
# Build and run ime-test.c, the system keyboard's dialog, over a stand-in for
# the parts of the SDK it uses.
# Usage: tests/input/ime-test.sh
set -e
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "${out:?}"' EXIT
mkdir "$out/psp2"
cat > "$out/psp2/libime.h" <<'H'
#pragma once
#include <stdint.h>
typedef uint16_t SceWChar16;
typedef uint32_t SceUInt32;
enum { SCE_IME_TYPE_DEFAULT, SCE_IME_TYPE_BASIC_LATIN, SCE_IME_TYPE_NUMBER,
	SCE_IME_TYPE_EXTENDED_NUMBER, SCE_IME_TYPE_URL, SCE_IME_TYPE_MAIL };
enum { SCE_IME_OPTION_MULTILINE = 1, SCE_IME_OPTION_NO_AUTO_CAPITALIZATION = 2,
	SCE_IME_OPTION_NO_ASSISTANCE = 4 };
enum { SCE_IME_ENTER_LABEL_DEFAULT };
H
cat > "$out/psp2/common_dialog.h" <<'H'
#define SCE_FALSE 0
typedef enum { SCE_COMMON_DIALOG_STATUS_NONE, SCE_COMMON_DIALOG_STATUS_RUNNING,
	SCE_COMMON_DIALOG_STATUS_FINISHED } SceCommonDialogStatus;
typedef struct { int enterButtonAssign; } SceCommonDialogConfigParam;
enum { SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE, SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS };
void sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *p);
int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *p);
H
cat > "$out/psp2/ime_dialog.h" <<'H'
#include <psp2/libime.h>
enum { SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT };
enum { SCE_IME_DIALOG_BUTTON_NONE, SCE_IME_DIALOG_BUTTON_CLOSE,
	SCE_IME_DIALOG_BUTTON_ENTER };
typedef struct { uint64_t supportedLanguages; int languagesForced;
	SceUInt32 type, option; const SceWChar16 *title; SceUInt32 maxTextLength;
	SceWChar16 *initialText, *inputTextBuffer; int textBoxMode, enterLabel,
	inputMethod; } SceImeDialogParam;
typedef struct { int button; } SceImeDialogResult;
void sceImeDialogParamInit(SceImeDialogParam *p);
int sceImeDialogInit(const SceImeDialogParam *p);
SceCommonDialogStatus sceImeDialogGetStatus(void);
int sceImeDialogGetResult(SceImeDialogResult *r);
int sceImeDialogTerm(void);
H
gcc -g -Wall -fsanitize=address,undefined -std=gnu99 -I"$out" -Ivita/input \
	-Ivita/platform -Ivita/surface -Ideps/libnsfb/include \
	tests/input/ime-test.c vita/input/vita_ime.c -o "$out/t"
"$out/t"
