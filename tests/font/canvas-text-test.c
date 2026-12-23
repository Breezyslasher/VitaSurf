/*
 * The canvas's own drawing (VitaSurf), vita/js/canvas.c, with the font code
 * the Vita draws text with, which the page harness has not: text upright
 * from the engine's glyphs and at a slant from their outlines, squeezed,
 * spaced and stroked, and then six hundred drawings of any kind with any
 * numbers, for what AddressSanitizer finds.
 *
 * With a second argument the text drawn is written there, as a PNG.
 */
#include "vita/js/canvas.c"

#include <stdio.h>

bool fb_font_init(void);
void fontstubs_init(const char *dir);
extern struct gui_layout_table *framebuffer_layout_table;

static struct netsurf_table table;
bitmap_fmt_t bitmap_fmt;
dom_string *corestring_dom___ns_key_canvas_node_data;
void vita_log(const char *fmt, ...) { (void) fmt; }
#define W 240
#define H 160

static int bad;

static void is(const char *what, bool ok, double got)
{
	if (!ok)
		bad++;
	printf("%s: canvas: %s: %.2f\n", ok ? "PASS" : "FAIL", what, got);
}

static struct vita_canvas *blank(void)
{
	static unsigned char px[W * H * 4];
	static struct vita_canvas c = { NULL, W, H, W * 4, px };

	canvas_recip_init();
	memset(px, 0, sizeof(px));
	return &c;
}

/** How much ink there is, in whole pixels, and where its middle is. */
static double ink(const struct vita_canvas *c, double *mx, double *my)
{
	double sum = 0, sx = 0, sy = 0;
	int x, y;

	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			double a = c->pixels[(y * W + x) * 4 + 3] / 255.0;

			sum += a;
			sx += a * x;
			sy += a * y;
		}
	}
	*mx = sum > 0 ? sx / sum : 0;
	*my = sum > 0 ? sy / sum : 0;
	return sum;
}

static bool near(double a, double b, double by)
{
	return fabs(a - b) <= by;
}

static double any(void)
{
	static const double odd[] = { 0, 1, -1, 0.5, 1e-9, 1e9, -1e9, 1e300,
		NAN, INFINITY, -INFINITY, 239.9999, 240, 4096, 65536, 3e9 };

	if (rand() % 12 == 0)
		return odd[rand() % 16];
	return (rand() % 40000 - 10000) / 100.0;
}

static void fuzz(int rounds)
{
	unsigned char src[17 * 13 * 4];
	struct vita_canvas *c = blank();
	int i, k;

	for (k = 0; k < (int) sizeof(src); k++)
		src[k] = (unsigned char) rand();
	for (i = 0; i < rounds; i++) {
		double pts[60], m[6], dash[5];
		int counts[4], left = 30, n = 0, sum = 0;
		struct vita_canvas_paint p;
		struct vita_canvas_stop stops[3] = { { 0, 0xff0000ff },
				{ 0.5, 0x00ff0080 }, { 1, 0x0000ffff } };
		struct vita_canvas_state st;
		struct vita_canvas_clip clip = { 0, 0, 0, 0, NULL }, more;
		struct vita_canvas_pen pen;
		struct vita_canvas_font font = { any(), rand() % 6, NULL,
				rand() % 1000, rand() & 1, 0, 0 };

		while (n < 4 && left > 0) {
			int take = rand() % 12;

			if (take > left)
				take = left;
			sum += take;
			left -= take;
			counts[n++] = rand() & 1 ? take : -take;
		}
		for (k = 0; k < sum * 2; k++)
			pts[k] = any();
		for (k = 0; k < 6; k++)
			m[k] = rand() % 3 ? (k == 0 || k == 3) : any();
		memset(&p, 0, sizeof(p));
		p.kind = (enum vita_canvas_paint_kind) (rand() % 5);
		p.rgba = (uint32_t) rand() * 3;
		p.x0 = any(); p.y0 = any(); p.r0 = fabs(any());
		p.x1 = any(); p.y1 = any(); p.r1 = fabs(any());
		p.stops = stops;
		p.n_stops = 3;
		if (!canvas_invert(m, p.inv))
			canvas_invert((double[6]) { 1, 0, 0, 1, 0, 0 }, p.inv);
		p.img = (struct vita_canvas_image) { src, 17, 13, 17 * 4,
				0, 1, 2, 3, false };
		p.sx1 = 17;
		p.sy1 = 13;
		p.smooth = rand() & 1;
		p.repeat_x = rand() & 1;
		p.repeat_y = rand() & 1;
		memset(&st, 0, sizeof(st));
		st.alpha = rand() & 1 ? 1 : (rand() % 100) / 100.0;
		st.op = (enum vita_canvas_op) (rand() & 1 ? 0 :
				rand() % CANVAS_OP_COUNT);
		if (rand() % 4 == 0) {
			st.shadow = 0x000000ff;
			st.shadow_x = rand() % 50 - 25;
			st.shadow_y = rand() % 50 - 25;
			st.shadow_blur = rand() % 40;
		}
		if (rand() % 3 == 0) {
			st.clipped = vita_canvas_clip_path(W, H, pts, counts,
					n, rand() & 1, NULL, &clip);
			if (st.clipped && rand() & 1) {
				vita_canvas_clip_path(W, H, pts, counts, 1,
						true, &clip, &more);
				free((void *) (uintptr_t) clip.mask);
				clip = more;
			}
			st.clip = clip;
		}
		for (k = 0; k < 5; k++)
			dash[k] = rand() % 20;
		pen = (struct vita_canvas_pen) { rand() % 30 + 0.5, 10,
				rand() % 3, rand() % 3, dash, rand() % 6,
				any(), { m[0], m[1], m[2], m[3], m[4], m[5] } };
		if (!isfinite(pen.dash_offset))
			pen.dash_offset = 0;
		switch (rand() % 6) {
		case 0:
		case 1:
			vita_canvas_fill_path(c, pts, counts, n, &p,
					rand() & 1, &st);
			break;
		case 2:
		case 3:
			vita_canvas_stroke_path(c, pts, counts, n, &p, &pen,
					&st);
			break;
		case 4:
			vita_canvas_draw_image(c, &p.img, rand() % 30 - 8,
					rand() % 20 - 4, rand() % 20,
					rand() % 20, m, rand() & 1, &st);
			for (k = 0; k < 6; k++)
				m[k] = k == 1 || k == 2 ? 0 : rand() % 90 - 9;
			vita_canvas_draw_image(c, &p.img, rand() % 10,
					rand() % 10, rand() % 8, rand() % 8,
					m, rand() & 1, &st);
			break;
		default:
			vita_canvas_text(c, any(), any(), m, "Agy \xe2\x82",
					7, &font, &p, rand() % 3, rand() % 6,
					0, rand() & 1 ? &pen : NULL, &st);
			vita_canvas_hit(pts, counts, n, true,
					rand() & 1 ? &pen : NULL, any(),
					any());
			break;
		}
		free((void *) (uintptr_t) clip.mask);
	}
}

int main(int argc, char **argv)
{
	static const char text[] = "Hamburg fog";
	const unsigned int len = sizeof(text) - 1;
	const double up[6] = { 1, 0, 0, 1, 0, 0 };
	/* a hair off upright, which draws outlines */
	const double off[6] = { 1, 1e-9, 0, 1, 0, 0 };
	const double turned[6] = { 0, 1, -1, 0, 120, 0 };
	const double twice[6] = { 2, 0, 0, 2, 0, 0 };
	struct vita_canvas_font f = { 20, PLOT_FONT_FAMILY_SANS_SERIF, NULL,
				      400, false, 0, 0 };
	struct vita_canvas_paint black = { .kind = CANVAS_PAINT_SOLID,
					   .rgba = 0xff };
	struct vita_canvas_pen pen = { 1, 10, 0, 0, NULL, 0, 0,
				       { 1, 0, 0, 1, 0, 0 } };
	struct vita_canvas_text_box box, wide;
	struct vita_canvas_state clear = { .alpha = 1, .op = CANVAS_OP_COPY };
	struct vita_canvas *c;
	double a, b, ax, ay, bx, by;

	fontstubs_init(argv[1]);
	if (!fb_font_init())
		return 1;
	guit = &table;
	table.layout = framebuffer_layout_table;
	bitmap_fmt.layout = BITMAP_LAYOUT_R8G8B8A8;

	vita_canvas_text_box(text, len, &f, &box);
	is("width", box.width > 100 && box.width < 140, box.width);
	is("ink's right", near(box.right, box.width, 3), box.right);
	is("ink's top, a capital's", near(box.top, 14.6, 1), box.top);
	is("ink's bottom, a g's", near(box.bottom, -4.2, 1), box.bottom);
	is("ascent and descent", box.ascent > 15 && box.descent > 3,
			box.ascent + box.descent);

	c = blank();
	vita_canvas_text(c, 10, 40, up, text, len, &f, &black, 0, 0, 0, NULL,
			NULL);
	a = ink(c, &ax, &ay);
	is("upright ink", a > 200 && a < 600, a);
	c = blank();
	vita_canvas_text(c, 10, 40, off, text, len, &f, &black, 0, 0, 0, NULL,
			NULL);
	b = ink(c, &bx, &by);
	is("outlines' ink the same", near(a, b, a * 0.15), b);
	is("and place", near(ax, bx, 1.5) && near(ay, by, 1), bx - ax);
	c = blank();
	vita_canvas_text(c, 10, 40, turned, text, len, &f, &black, 0, 0, 0,
			NULL, NULL);
	b = ink(c, &bx, &by);
	is("turned ink the same", near(a, b, a * 0.15), b);
	is("turned to run down", near(bx, 120 - ay, 1.5) && near(by, ax, 1.5),
			by);
	c = blank();
	vita_canvas_text(c, 10, 40, up, text, len, &f, &black, 0, 0, 60, NULL,
			NULL);
	b = ink(c, &bx, &by);
	is("squeezed to 60", near(bx, 10 + (ax - 10) * 60 / box.width, 2), bx);
	c = blank();
	vita_canvas_text(c, 120, 40, up, text, len, &f, &black, 1, 0, 0, NULL,
			NULL);
	ink(c, &bx, &by);
	is("centred", near(bx, 120, 3), bx);
	c = blank();
	vita_canvas_text(c, 10, 40, up, text, len, &f, &black, 0, 1, 0, NULL,
			NULL);
	ink(c, &bx, &by);
	is("hung from its top", by > ay + 12 && by < ay + 20, by - ay);
	c = blank();
	vita_canvas_text(c, 5, 20, twice, text, 4, &f, &black, 0, 0, 0, NULL,
			NULL);
	b = ink(c, &bx, &by);
	c = blank();
	f.size = 40;
	vita_canvas_text(c, 10, 40, up, text, 4, &f, &black, 0, 0, 0, NULL,
			NULL);
	is("twice as large", near(b, ink(c, &ax, &ay), b * 0.05), b);
	is("in the same place", near(ax, bx, 1.5) && near(ay, by, 1.5),
			ax - bx);
	f.size = 20;
	f.letter = 5;
	f.word = 7;
	vita_canvas_text_box(text, len, &f, &wide);
	is("letters and words apart", near(wide.width - box.width,
			11 * 5 + 7, 0.01), wide.width - box.width);
	f.letter = f.word = 0;
	c = blank();
	vita_canvas_text(c, 10, 40, up, text, len, &f, &black, 0, 0, 0, &pen,
			NULL);
	b = ink(c, &bx, &by);
	is("stroked", b > a * 0.5 && b < a * 2 && near(bx, 10 + box.width / 2,
			5), b);
	c = blank();
	memset(c->pixels, 0xff, W * H * 4);
	vita_canvas_text(c, 10, 40, up, text, len, &f, &black, 0, 0, 0, NULL,
			&clear);
	b = ink(c, &bx, &by);
	is("copied over all there was", near(a, b, a * 0.15), b);

	if (argc > 2) {
		struct vita_canvas_state dark = { .alpha = 1,
				.shadow = 0x00000080, .shadow_x = 3,
				.shadow_y = 3, .shadow_blur = 4 };
		const double slant[6] = { 0.95, 0.3, -0.3, 0.95, 60, 10 };
		struct vita_canvas_image img;
		unsigned char *png;
		size_t n;
		FILE *out = fopen(argv[2], "wb");

		c = blank();
		memset(c->pixels, 0xff, W * H * 4);
		vita_canvas_text(c, 8, 24, up, text, len, &f, &black, 0, 0, 0,
				NULL, NULL);
		vita_canvas_text(c, 8, 48, off, text, len, &f, &black, 0, 0, 0,
				NULL, NULL);
		vita_canvas_text(c, 8, 72, up, text, len, &f, &black, 0, 0, 0,
				&pen, NULL);
		f.size = 28;
		black.rgba = 0x2060c0ff;
		vita_canvas_text(c, 8, 80, slant, text, len, &f, &black, 0, 0,
				0, NULL, &dark);
		vita_canvas_as_image(c, &img);
		if (vita_canvas_encode(&img, 0, 1, &png, &n))
			fwrite(png, 1, n, out);
		fclose(out);
	}
	fflush(stdout);
	srand(7);
	fuzz(600);
	printf("PASS: canvas: six hundred drawings of any kind\n");

	/* an emoji is a picture, upright, turned and larger than the page's
	 * glyphs, whatever the paint */
	{
		static const char face[] = "\xf0\x9f\x98\x80";
		const double *how[3] = { up, turned, twice };
		static const char *const names[3] = { "a face upright",
				"a face turned", "a face twice as large" };
		int i, k;

		for (i = 0; i < 3; i++) {
			int colour = 0;

			f.size = i == 2 ? 30 : 24;
			f.letter = f.word = 0;
			c = blank();
			vita_canvas_text(c, i == 2 ? 5 : 40, i == 2 ? 30 : 40,
					how[i], face, 4, &f, &black, 0, 0, 0,
					NULL, NULL);
			for (k = 0; k < W * H; k++) {
				const unsigned char *q = c->pixels + k * 4;

				colour += q[3] > 128 && q[0] > q[2] + 40;
			}
			is(names[i], colour > (i == 2 ? 1500 : 300), colour);
		}
	}
	return bad != 0;
}
