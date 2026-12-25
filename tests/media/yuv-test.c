/*
 * yuv420_to_rgba (vita/media/yuv.c) against the standards' matrices, for
 * every luma with a spread of colours, and at every width up to 40, where
 * the NEON code hands over to the plain. Built as ARM by run.sh as well.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yuv.h"

static int fails;

static int clip(double v)
{
	return v < 0 ? 0 : (v > 255 ? 255 : (int)floor(v + 0.5));
}

static int off(int a, int b)
{
	return a > b ? a - b : b - a;
}

int main(void)
{
	static uint8_t y[2 * 256], u[128], v[128], out[2 * 256 * 4];
	static uint8_t wide[2 * 48 * 4], edge[2 * 48 * 4];
	int hd, full, a, b, i, w, worst = 0;

	for (i = 0; i < 512; i++) {
		y[i] = (uint8_t)i;
	}
	for (hd = 0; hd < 2; hd++)
	for (full = 0; full < 2; full++)
	for (a = 0; a < 256; a += 5)
	for (b = 0; b < 256; b += 5) {
		struct yuv_colour c = { hd, full };
		double kr = hd ? 0.2126 : 0.299, kb = hd ? 0.0722 : 0.114;
		double kg = 1 - kr - kb;
		double cs = full ? 1 : 255.0 / 224, ys = full ? 1 : 255.0 / 219;
		double d = (a - 128) * cs, e = (b - 128) * cs;

		memset(u, a, sizeof(u));
		memset(v, b, sizeof(v));
		yuv420_to_rgba(y, 256, u, v, 128, 256, 1, c, out, 1024);
		for (i = 0; i < 256; i++) {
			double l = ((full ? i : (i < 16 ? 16 : i) - 16)) * ys;
			int r = clip(l + 2 * (1 - kr) * e);
			int g = clip(l - 2 * kb * (1 - kb) / kg * d -
				     2 * kr * (1 - kr) / kg * e);
			int bl = clip(l + 2 * (1 - kb) * d);
			int m = off(r, out[4 * i]);

			m = off(g, out[4 * i + 1]) > m ?
				off(g, out[4 * i + 1]) : m;
			m = off(bl, out[4 * i + 2]) > m ?
				off(bl, out[4 * i + 2]) : m;
			worst = m > worst ? m : worst;
			if (out[4 * i + 3] != 255) {
				fails++;
			}
		}
	}
	printf("%s colours within 3 of the standards' (%d)\n",
	       worst <= 3 ? "ok  " : "FAIL", worst);
	fails += worst > 3;
	srand(1);
	for (i = 0; i < 128; i++) {
		u[i] = (uint8_t)rand();
		v[i] = (uint8_t)rand();
	}
	for (i = 0; i < 512; i++) {
		y[i] = (uint8_t)rand();
	}
	for (hd = 0; hd < 4; hd++) {
		struct yuv_colour c = { hd & 1, hd >> 1 };

		/* 48 wide is NEON's throughout, one at a time never is */
		yuv420_to_rgba(y, 48, u, v, 24, 48, 2, c, wide, 48 * 4);
		for (w = 1; w <= 48; w++) {
			memset(edge, 7, sizeof(edge));
			yuv420_to_rgba(y, 48, u, v, 24, w, 2, c, edge, 48 * 4);
			for (i = 0; i < 2 * 48 * 4; i++) {
				int want = i / 4 % 48 < w ? wide[i] : 7;

				if (edge[i] != want) {
					printf("FAIL width %d at %d\n", w, i);
					fails++;
					break;
				}
			}
		}
	}
	if (fails == 0) {
		printf("ok   every width the same\n");
	}
	return fails != 0;
}
