/* The zones of vita/js/timezone.c against the system's time zone database:
 * all of them from 2023, and those most people are in from 1997. And which one
 * is taken for a clock. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "timezone.c"

static int bad;

static void is(const char *what, int ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

static void against(size_t i, int64_t from)
{
	struct tm tm;
	int64_t t;
	int wrong = 0;

	setenv("TZ", zones[i].name, 1);
	tzset();
	the_zone = &zones[i];
	for (t = from; t < 2145916800; t += 1800) {
		time_t x = (time_t)t;

		localtime_r(&x, &tm);
		wrong += tm.tm_gmtoff != vita_zone_offset(t) * 60 ||
			(tm.tm_isdst > 0) != (vita_zone_called(t) != zones[i].is);
	}
	is(zones[i].name, wrong == 0);
}

static int takes(int64_t now, int offset, const char *lang, const char *name)
{
	vita_zone_find(NULL, now, offset, lang);
	return vita_zone_name() != NULL && strcmp(vita_zone_name(), name) == 0;
}

int main(void)
{
	static const char *old[] = { "America/New_York", "America/Chicago",
		"America/Denver", "America/Los_Angeles", "America/Phoenix",
		"Europe/London", "Europe/Berlin", "Europe/Paris",
		"Europe/Athens", "Asia/Tokyo", "Asia/Kolkata",
		"Asia/Shanghai", "Pacific/Auckland" };
	const int64_t january = 1767700800, july = 1783339200;
	size_t i, j;

	for (i = 0; i < sizeof(zones) / sizeof(zones[0]); i++) {
		int64_t from = 1672531200;	/* 2023 */

		/* Dublin is the one whose summer time is its standard one,
		 * and not here */
		for (j = 0; j < sizeof(old) / sizeof(old[0]); j++)
			if (strcmp(old[j], zones[i].name) == 0)
				from = 852076800;	/* 1997 */
		against(i, from);
	}
	is("a clock of -5 in January", takes(january, -300, "en-US",
					     "America/New_York"));
	is("a clock of -4 in July", takes(july, -240, "en-US",
					  "America/New_York"));
	is("a clock of -5 in July", takes(july, -300, "en-US",
					  "America/Chicago"));
	is("a clock of -7 in July", takes(july, -420, NULL,
					  "America/Los_Angeles"));
	is("a clock of 1 in January, French", takes(january, 60, "fr",
						    "Europe/Paris"));
	is("a clock of 2 in July, Polish", takes(july, 120, "pl-PL",
						 "Europe/Warsaw"));
	is("a clock of 9, Korean", takes(july, 540, "ko", "Asia/Seoul"));
	is("a clock of 0 in January", takes(january, 0, "en",
					    "Europe/London"));
	is("a clock of 8:45", (vita_zone_find(NULL, july, 525, "en"),
			       vita_zone_name() == NULL));
	vita_zone_find("UTC", july, 0, "en");
	is("one that is named", strcmp(vita_zone_name(), "UTC") == 0 &&
	   strcmp(vita_zone_called(0), "Coordinated Universal") == 0);
	printf(bad ? "%d failed\n" : "all passed\n", bad);
	return bad != 0;
}
