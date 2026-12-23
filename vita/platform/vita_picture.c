/*
 * Saving a page's image: the file as the server sent it, not the decoded
 * copy on screen, which is capped at the screen's size. WebP, which the
 * Vita's own apps cannot open, is written as a PNG.
 *
 * A JPEG, PNG or BMP goes through the system's photo export, which puts
 * it where the system chooses and lists it in the Photos app. Anything
 * else, and anything the export refuses, is written as a file with the rest
 * of VitaSurf's data, which is the one place it writes to itself; in the
 * system's own picture folder it would not be listed either.
 *
 * Photos shows a grey "?" for a file it cannot decode, so what it is
 * given is kept plain: a progressive JPEG is rewritten as a baseline one
 * (without loss), and a PNG or WebP as an 8-bit RGB PNG on white.
 *
 * The work is done a step at a time on the scheduler, so the screen is
 * redrawn between steps and a progress bar moves.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>
#include <png.h>

#include <psp2/apputil.h>
#include <psp2/io/stat.h>
#include <psp2/photoexport.h>
#include <psp2/sysmodule.h>
#include <sys/stat.h>

#ifdef VITASURF_HAVE_WEBP
#include <webp/decode.h>
#endif

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "content/hlcache.h"
#include "netsurf/content.h"
#include "netsurf/window.h"
#include "desktop/gui_internal.h"
#include "framebuffer/schedule.h"

#include <libnsfb.h>
#include "vita_menu.h"

#include "avif.h"
#include "vita_platform.h"
#include "vita_picture.h"

#define PICTURE_DIR VITASURF_DATA_DIR "/pictures"
/* where a file waits to be exported: the export copies it */
#define EXPORT_DIR  VITASURF_DATA_DIR "/export"

/* what the export wants of its caller, as VitaShell gives it */
#define EXPORT_VERSION   0x03150021
#define EXPORT_WORK_SIZE (64 * 1024)

/* written this much at a time, the bar moving between */
#define CHUNK (64 * 1024)
/* long enough for the main loop to draw the bar */
#define STEP_MS 20

/* the largest image decoded to be converted: 24 MB of pixels */
#define CONVERT_MAX_PIXELS (8 * 1000 * 1000)

/** The extension the bytes call for, whatever the address says. */
static const char *extension(const uint8_t *d, size_t n)
{
	if (n >= 3 && d[0] == 0xff && d[1] == 0xd8 && d[2] == 0xff) return "jpg";
	if (n >= 4 && memcmp(d, "\x89PNG", 4) == 0) return "png";
	if (n >= 4 && memcmp(d, "GIF8", 4) == 0) return "gif";
	if (n >= 2 && memcmp(d, "BM", 2) == 0) return "bmp";
	if (n >= 12 && memcmp(d, "RIFF", 4) == 0 &&
	    memcmp(d + 8, "WEBP", 4) == 0) return "webp";
	if (n >= 4 && d[0] == 0 && d[1] == 0 && d[2] == 1 && d[3] == 0) return "ico";
	if (n >= 2 && d[0] == 0xff && d[1] == 0x0a) return "jxl";
	if (vita_avif_is(d, n)) return "avif";
	return "svg";
}

/** A file name from the address's last part, without its extension. */
static void base_name(const char *url, char *out, size_t len)
{
	const char *end = url + strcspn(url, "?#");
	const char *p = end, *dot = NULL;
	size_t n = 0;

	if (strncmp(url, "data:", 5) == 0) {
		snprintf(out, len, "image");
		return;
	}
	while (p > url && p[-1] != '/') {
		p--;
		if (*p == '.' && dot == NULL) dot = p;
	}
	if (dot != NULL && dot > p) end = dot;
	for (; p < end && n < len - 1; p++) {
		unsigned char c = (unsigned char)*p;

		if (c <= 0x20 || c > 0x7e || strchr("/\\:*?\"<>|%", c) != NULL) {
			c = '_';
		}
		out[n++] = (char)c;
	}
	out[n] = '\0';
	if (n == 0 || out[0] == '.') snprintf(out, len, "image");
}

/** A path in a folder that is not taken yet. */
static bool free_path(const char *dir, const char *base, const char *ext,
		      char *path, size_t len)
{
	struct stat st;
	int n;

	snprintf(path, len, "%s/%s.%s", dir, base, ext);
	for (n = 1; stat(path, &st) == 0; n++) {
		if (n >= 1000) return false;
		snprintf(path, len, "%s/%s (%d).%s", dir, base, n, ext);
	}
	return true;
}

/** Write 8-bit RGB as a PNG. False leaves nothing behind. */
static bool write_rgb_png(const char *path, const uint8_t *rgb, int w, int h)
{
	png_image image;
	bool ok;

	memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	image.width = (png_uint_32)w;
	image.height = (png_uint_32)h;
	image.format = PNG_FORMAT_RGB;
	ok = png_image_write_to_file(&image, path, 0, rgb, 0, NULL) != 0;
	if (!ok) remove(path);
	return ok;
}

/** Rewrite any PNG as a plain one. */
static bool plain_png(const char *path, const uint8_t *data, size_t size)
{
	static const png_color white = { 255, 255, 255 };
	png_image image;
	uint8_t *rgb;
	bool ok = false;

	memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_memory(&image, data, size)) {
		return false;
	}
	vita_log("picture: PNG %ux%u", (unsigned int)image.width,
		 (unsigned int)image.height);
	if (image.width == 0 || image.height == 0 ||
	    image.height > CONVERT_MAX_PIXELS / image.width) {
		png_image_free(&image);
		return false;
	}
	image.format = PNG_FORMAT_RGB;
	rgb = malloc(PNG_IMAGE_SIZE(image));
	if (rgb != NULL && png_image_finish_read(&image, &white, rgb, 0, NULL)) {
		ok = write_rgb_png(path, rgb, (int)image.width,
				   (int)image.height);
	}
	png_image_free(&image);
	free(rgb);
	return ok;
}

struct jpeg_fail {
	struct jpeg_error_mgr base;
	jmp_buf jump;
};

static void jpeg_fail_exit(j_common_ptr c)
{
	longjmp(((struct jpeg_fail *)c->err)->jump, 1);
}

/**
 * Rewrite a progressive JPEG as a baseline one, coefficient for
 * coefficient. False for one that is baseline already, or on failure.
 */
static bool baseline_jpeg(const char *path, const uint8_t *data, size_t size)
{
	struct jpeg_decompress_struct in;
	struct jpeg_compress_struct out;
	struct jpeg_fail fail;
	jvirt_barray_ptr *coefficients;
	FILE *volatile f = NULL;
	volatile bool ok = false;

	memset(&in, 0, sizeof(in));
	memset(&out, 0, sizeof(out));
	in.err = out.err = jpeg_std_error(&fail.base);
	fail.base.error_exit = jpeg_fail_exit;
	if (setjmp(fail.jump) == 0) {
		jpeg_create_decompress(&in);
		jpeg_create_compress(&out);
		jpeg_mem_src(&in, (unsigned char *)data, size);
		jpeg_read_header(&in, TRUE);
		vita_log("picture: JPEG %ux%u, %d components%s",
			 (unsigned int)in.image_width,
			 (unsigned int)in.image_height, in.num_components,
			 in.progressive_mode ? ", progressive" : "");
		if (in.progressive_mode &&
		    in.image_height <= CONVERT_MAX_PIXELS / in.image_width) {
			coefficients = jpeg_read_coefficients(&in);
			f = fopen(path, "wb");
			if (f != NULL) {
				jpeg_stdio_dest(&out, f);
				jpeg_copy_critical_parameters(&in, &out);
				jpeg_write_coefficients(&out, coefficients);
				jpeg_finish_compress(&out);
				jpeg_finish_decompress(&in);
				ok = true;
			}
		}
	}
	jpeg_destroy_compress(&out);
	jpeg_destroy_decompress(&in);
	if (f != NULL) {
		if (fclose(f) != 0) ok = false;
		if (!ok) remove(path);
	}
	return ok;
}

/** Write decoded pixels as a PNG, what is clear in them white. */
static bool flat_png(const char *path, uint8_t *rgba, int w, int h,
		     bool premultiplied)
{
	int i, c;

	/* packing to three bytes a pixel in place */
	for (i = 0; i < w * h; i++) {
		unsigned int a = rgba[i * 4 + 3];

		for (c = 0; c < 3; c++) {
			unsigned int v = rgba[i * 4 + c];

			v = (premultiplied ? v * 255 : v * a) + 255 * (255 - a);
			rgba[i * 3 + c] = (uint8_t)(v >= 255 * 255 ? 255 :
						    v / 255);
		}
	}
	return write_rgb_png(path, rgba, w, h);
}

#ifdef VITASURF_HAVE_WEBP
/** Write a still WebP as a PNG. */
static bool webp_png(const char *path, const uint8_t *data, size_t size)
{
	uint8_t *rgba;
	int w = 0, h = 0;
	bool ok;

	if (!WebPGetInfo(data, size, &w, &h) || w <= 0 || h <= 0 ||
	    h > CONVERT_MAX_PIXELS / w) {
		return false;
	}
	vita_log("picture: WebP %dx%d", w, h);
	rgba = WebPDecodeRGBA(data, size, &w, &h);
	if (rgba == NULL) return false;
	ok = flat_png(path, rgba, w, h, false);
	WebPFree(rgba);
	return ok;
}
#endif

/** Write an AVIF as a PNG. */
static bool avif_png(const char *path, const uint8_t *data, size_t size)
{
	struct avif_info info;
	uint8_t *rgba;
	bool ok;

	if (!vita_avif_info(data, size, &info) ||
	    info.height > CONVERT_MAX_PIXELS / info.width) {
		return false;
	}
	vita_log("picture: AVIF %dx%d", info.width, info.height);
	rgba = malloc((size_t)info.width * (size_t)info.height * 4);
	if (rgba == NULL) return false;
	ok = vita_avif_decode(data, size, 1, rgba, (size_t)info.width * 4) &&
		flat_png(path, rgba, info.width, info.height,
			 info.premultiplied);
	free(rgba);
	return ok;
}

/** Load what the export needs, the first time. */
static bool export_ready(void)
{
	static bool ready;
	int ret;

	if (ready) return true;
	ret = sceSysmoduleLoadModule(SCE_SYSMODULE_PHOTO_EXPORT);
	if (ret < 0) {
		vita_log("picture: no photo export module (0x%08x)",
			 (unsigned int)ret);
		return false;
	}
	ret = sceAppUtilPhotoMount();
	if (ret < 0) {
		/* said, and the export tried all the same */
		vita_log("picture: photo mount: 0x%08x", (unsigned int)ret);
	}
	ready = true;
	return true;
}

/** Hand a file to the Photos app. out is where the system put it. */
static bool export_photo(const char *path, char *out, size_t outlen)
{
	static uint8_t work[EXPORT_WORK_SIZE] __attribute__((aligned(64)));
	PhotoExportParam param;
	int ret;

	if (!export_ready()) return false;
	memset(&param, 0, sizeof(param));
	param.version = EXPORT_VERSION;
	out[0] = '\0';
	ret = scePhotoExportFromFile(path, &param, work, NULL, NULL, out,
				     (SceSize)outlen);
	if (ret < 0) {
		vita_log("picture: export of %s failed: 0x%08x", path,
			 (unsigned int)ret);
		return false;
	}
	return true;
}

/* The one save under way. */
static struct {
	enum { IDLE, CONVERT, WRITE, EXPORT, DONE } step;
	struct gui_window *gw;
	uint8_t *data;            /* a copy: the page may go meanwhile */
	size_t size, written;
	FILE *f;
	const char *ext;
	char base[80];
	char path[160];           /* the file being written */
	bool staged;              /* in EXPORT_DIR, for the export */
} job;

/* the last file exported, removed at the next save, not under Photos' feet */
static char last_staged[160];

static void say(const char *status)
{
	if (job.gw != NULL && guit->window->set_status != NULL) {
		guit->window->set_status(job.gw, status);
	}
}

static void finish(const char *status, const char *label)
{
	if (job.f != NULL) {
		fclose(job.f);
		job.f = NULL;
		remove(job.path);
	}
	free(job.data);
	job.data = NULL;
	say(status);
	vita_menu_progress(label, 100);
	job.step = DONE;
}

/** Choose the path to write in a folder, for job.ext. */
static bool place(const char *dir)
{
	sceIoMkdir(dir, 0777);
	return free_path(dir, job.base, job.ext, job.path, sizeof(job.path));
}

/** Rewrite the image plainly into the staging folder, where it needs it. */
static bool convert(void)
{
	const char *sent = job.ext;

#ifdef VITASURF_HAVE_WEBP
	if (strcmp(sent, "webp") == 0) {
		job.ext = "png";
		if (place(EXPORT_DIR) && webp_png(job.path, job.data, job.size)) {
			return true;
		}
	}
#endif
	if (strcmp(sent, "avif") == 0) {
		job.ext = "png";
		if (place(EXPORT_DIR) && avif_png(job.path, job.data, job.size)) {
			return true;
		}
	}
	if (strcmp(sent, "png") == 0 && place(EXPORT_DIR) &&
	    plain_png(job.path, job.data, job.size)) {
		return true;
	}
	if (strcmp(sent, "jpg") == 0 && place(EXPORT_DIR) &&
	    baseline_jpeg(job.path, job.data, job.size)) {
		return true;
	}
	job.ext = sent;
	return false;
}

static void step(void *unused)
{
	char listed[256];
	char status[320];
	struct stat st;
	size_t n;

	(void)unused;
	switch (job.step) {
	case CONVERT:
		if (convert()) {
			job.staged = true;
			job.step = EXPORT;
			vita_menu_progress("Adding to Photos", 70);
			break;
		}
		job.staged = strcmp(job.ext, "jpg") == 0 ||
			     strcmp(job.ext, "png") == 0 ||
			     strcmp(job.ext, "bmp") == 0;
		if (!place(job.staged ? EXPORT_DIR : PICTURE_DIR) ||
		    (job.f = fopen(job.path, "wb")) == NULL) {
			finish("Could not save the image", "Save failed");
			break;
		}
		job.step = WRITE;
		break;
	case WRITE:
		n = job.size - job.written;
		if (n > CHUNK) n = CHUNK;
		if (fwrite(job.data + job.written, 1, n, job.f) != n) {
			finish("Could not save the image", "Save failed");
			break;
		}
		job.written += n;
		vita_menu_progress("Saving image", 10 +
				(int)((uint64_t)job.written * 60 / job.size));
		if (job.written < job.size) break;
		if (fclose(job.f) != 0) {
			job.f = NULL;
			remove(job.path);
			finish("Could not save the image", "Save failed");
			break;
		}
		job.f = NULL;
		if (job.staged) {
			job.step = EXPORT;
			vita_menu_progress("Adding to Photos", 70);
		} else {
			vita_log("picture: saved %s", job.path);
			snprintf(status, sizeof(status),
				 "Saved %s (not in Photos)", job.path);
			finish(status, "Saved, not in Photos");
		}
		break;
	case EXPORT:
		if (stat(job.path, &st) != 0) st.st_size = 0;
		vita_log("picture: exporting %s, %u bytes (sent %u)", job.path,
			 (unsigned int)st.st_size, (unsigned int)job.size);
		if (export_photo(job.path, listed, sizeof(listed))) {
			snprintf(last_staged, sizeof(last_staged), "%s",
				 job.path);
			if (stat(listed, &st) == 0) {
				vita_log("picture: exported to %s, %u bytes",
					 listed, (unsigned int)st.st_size);
			} else {
				vita_log("picture: exported to '%s', which "
					 "cannot be looked at", listed);
			}
			snprintf(status, sizeof(status), "Saved to Photos: %s",
				 listed);
			finish(status, "Saved to Photos");
		} else {
			/* refused: the same bytes, as a file */
			remove(job.path);
			job.staged = false;
			job.written = 0;
			job.ext = extension(job.data, job.size);
			if (!place(PICTURE_DIR) ||
			    (job.f = fopen(job.path, "wb")) == NULL) {
				finish("Could not save the image",
				       "Save failed");
				break;
			}
			job.step = WRITE;
		}
		break;
	case DONE:
		vita_menu_progress(NULL, -1);
		job.step = IDLE;
		return;
	case IDLE:
		return;
	}
	/* a finished bar stays long enough to be read */
	framebuffer_schedule(job.step == DONE ? 2000 : STEP_MS, step, NULL);
}

void vita_picture_save(struct hlcache_handle *h, struct gui_window *gw)
{
	const uint8_t *data;
	size_t size = 0;

	if (job.step != IDLE && job.step != DONE) {
		return;  /* one at a time; its bar is on the screen */
	}
	if (last_staged[0] != '\0') {
		remove(last_staged);
		last_staged[0] = '\0';
	}
	memset(&job, 0, sizeof(job));
	job.gw = gw;
	data = content_get_source_data(h, &size);
	if (data != NULL && size > 0) {
		job.data = malloc(size);
	}
	if (job.data == NULL) {
		vita_log("picture: not saved (%u bytes)", (unsigned int)size);
		finish("Could not save the image", "Save failed");
		framebuffer_schedule(2000, step, NULL);
		return;
	}
	memcpy(job.data, data, size);
	job.size = size;
	job.ext = extension(data, size);
	base_name(nsurl_access(hlcache_handle_get_url(h)), job.base,
		  sizeof(job.base));
	job.step = CONVERT;
	vita_menu_progress("Saving image", 5);
	framebuffer_schedule(STEP_MS, step, NULL);
}
