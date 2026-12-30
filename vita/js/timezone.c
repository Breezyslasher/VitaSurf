/*
 * Time zones, for the console's clock (VitaSurf; see timezone.h).
 *
 * One or two zones for each offset a clock can have: the one most people with
 * that offset are in, those of the languages the console can be set to, and
 * one without summer time where the first has it. Rules are today's, with
 * those before 2007 for America. The names are CLDR's English ones, as
 * browsers write them after a date.
 */
#include <stddef.h>
#include <string.h>

#include "timezone.h"

enum rule { NONE, US, EU, AU, NZ };

static const struct zone {
	const char *name;
	short std;		/* minutes ahead of UTC, not in summer time */
	unsigned char rule;
	const char *langs;	/* languages it is the first for */
	const char *is, *summer;	/* before " Time" */
} zones[] = {
	{ "Pacific/Honolulu", -600, NONE, "", "Hawaii-Aleutian Standard", NULL },
	{ "America/Anchorage", -540, US, "", "Alaska Standard", "Alaska Daylight" },
	{ "America/Los_Angeles", -480, US, "", "Pacific Standard", "Pacific Daylight" },
	{ "America/Denver", -420, US, "", "Mountain Standard", "Mountain Daylight" },
	{ "America/Phoenix", -420, NONE, "", "Mountain Standard", NULL },
	{ "America/Chicago", -360, US, "", "Central Standard", "Central Daylight" },
	{ "America/Mexico_City", -360, NONE, "es", "Central Standard", NULL },
	{ "America/New_York", -300, US, "", "Eastern Standard", "Eastern Daylight" },
	{ "America/Bogota", -300, NONE, "es", "Colombia Standard", NULL },
	{ "America/Halifax", -240, US, "", "Atlantic Standard", "Atlantic Daylight" },
	{ "America/Caracas", -240, NONE, "es", "Venezuela", NULL },
	{ "America/St_Johns", -210, US, "", "Newfoundland Standard", "Newfoundland Daylight" },
	{ "America/Sao_Paulo", -180, NONE, "pt", "Brasilia Standard", NULL },
	{ "America/Argentina/Buenos_Aires", -180, NONE, "es", "Argentina Standard", NULL },
	{ "America/Noronha", -120, NONE, "", "Fernando de Noronha Standard", NULL },
	{ "Atlantic/Azores", -60, EU, "", "Azores Standard", "Azores Summer" },
	{ "Atlantic/Cape_Verde", -60, NONE, "", "Cape Verde Standard", NULL },
	{ "Europe/London", 0, EU, "", "Greenwich Mean", "British Summer" },
	{ "Europe/Lisbon", 0, EU, "pt", "Western European Standard", "Western European Summer" },
	{ "Africa/Abidjan", 0, NONE, "", "Greenwich Mean", NULL },
	{ "Europe/Berlin", 60, EU, "de", "Central European Standard", "Central European Summer" },
	{ "Europe/Paris", 60, EU, "fr", "Central European Standard", "Central European Summer" },
	{ "Europe/Madrid", 60, EU, "es", "Central European Standard", "Central European Summer" },
	{ "Europe/Rome", 60, EU, "it", "Central European Standard", "Central European Summer" },
	{ "Europe/Amsterdam", 60, EU, "nl", "Central European Standard", "Central European Summer" },
	{ "Europe/Warsaw", 60, EU, "pl", "Central European Standard", "Central European Summer" },
	{ "Europe/Stockholm", 60, EU, "sv", "Central European Standard", "Central European Summer" },
	{ "Europe/Copenhagen", 60, EU, "da", "Central European Standard", "Central European Summer" },
	{ "Europe/Oslo", 60, EU, "no nb", "Central European Standard", "Central European Summer" },
	{ "Africa/Lagos", 60, NONE, "", "West Africa", NULL },
	{ "Europe/Athens", 120, EU, "", "Eastern European Standard", "Eastern European Summer" },
	{ "Europe/Helsinki", 120, EU, "fi", "Eastern European Standard", "Eastern European Summer" },
	{ "Africa/Johannesburg", 120, NONE, "", "South Africa Standard", NULL },
	{ "Europe/Moscow", 180, NONE, "ru", "Moscow Standard", NULL },
	{ "Europe/Istanbul", 180, NONE, "tr", "T\xc3\xbcrkiye Standard", NULL },
	{ "Asia/Riyadh", 180, NONE, "", "Arabian Standard", NULL },
	{ "Asia/Tehran", 210, NONE, "", "Iran Standard", NULL },
	{ "Asia/Dubai", 240, NONE, "", "Gulf Standard", NULL },
	{ "Asia/Kabul", 270, NONE, "", "Afghanistan", NULL },
	{ "Asia/Karachi", 300, NONE, "", "Pakistan Standard", NULL },
	{ "Asia/Kolkata", 330, NONE, "", "India Standard", NULL },
	{ "Asia/Kathmandu", 345, NONE, "", "Nepal", NULL },
	{ "Asia/Dhaka", 360, NONE, "", "Bangladesh Standard", NULL },
	{ "Asia/Yangon", 390, NONE, "", "Myanmar", NULL },
	{ "Asia/Bangkok", 420, NONE, "", "Indochina", NULL },
	{ "Asia/Singapore", 480, NONE, "", "Singapore Standard", NULL },
	{ "Asia/Shanghai", 480, NONE, "zh", "China Standard", NULL },
	{ "Asia/Tokyo", 540, NONE, "ja", "Japan Standard", NULL },
	{ "Asia/Seoul", 540, NONE, "ko", "Korean Standard", NULL },
	{ "Australia/Adelaide", 570, AU, "", "Australian Central Standard", "Australian Central Daylight" },
	{ "Australia/Darwin", 570, NONE, "", "Australian Central Standard", NULL },
	{ "Australia/Sydney", 600, AU, "", "Australian Eastern Standard", "Australian Eastern Daylight" },
	{ "Australia/Brisbane", 600, NONE, "", "Australian Eastern Standard", NULL },
	{ "Pacific/Noumea", 660, NONE, "", "New Caledonia Standard", NULL },
	{ "Pacific/Auckland", 720, NZ, "", "New Zealand Standard", "New Zealand Daylight" },
	{ "Pacific/Fiji", 720, NONE, "", "Fiji Standard", NULL },
	{ "Pacific/Tongatapu", 780, NONE, "", "Tonga Standard", NULL },
	/* after the rest: a clock with no offset is London's in winter */
	{ "UTC", 0, NONE, "", "Coordinated Universal", NULL },
};

static const struct zone *the_zone;

/* days since 1970 of a date, months from 1 */
static int64_t days_of(int64_t y, int m, int d)
{
	int64_t era, yoe, doy;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

/* the year a time is in, in UTC */
static int64_t year_of(int64_t t)
{
	int64_t days = (t >= 0 ? t : t - 86399) / 86400;
	int64_t y = 1970 + days / 366 - (days < 0 ? 1 : 0);

	while (days_of(y + 1, 1, 1) <= days)
		y++;
	while (days_of(y, 1, 1) > days)
		y--;
	return y;
}

/* the first Sunday from a day on, that day among them */
static int64_t sunday_from(int64_t y, int m, int d)
{
	int64_t day = days_of(y, m, d);
	int week = (int)(((day + 4) % 7 + 7) % 7);	/* 1970 began on a Thursday */

	return day + (7 - week) % 7;
}

/* whether it is summer time in a zone at a time */
static int summer(const struct zone *z, int64_t t)
{
	int64_t std = z->std * 60, y, from, to;

	if (z->rule == NONE)
		return 0;
	y = year_of(t + std);
	switch (z->rule) {
	case US:
		if (y < 1967)
			return 0;
		from = y >= 2007 ? sunday_from(y, 3, 8) : y >= 1987 ?
			sunday_from(y, 4, 1) : sunday_from(y, 4, 24);
		to = y >= 2007 ? sunday_from(y, 11, 1) : sunday_from(y, 10, 25);
		/* at two by the clock there is */
		return t >= from * 86400 + 7200 - std &&
			t < to * 86400 + 3600 - std;
	case EU:
		if (y < 1980)
			return 0;
		from = sunday_from(y, 3, 25);
		to = y >= 1996 ? sunday_from(y, 10, 25) : sunday_from(y, 9, 24);
		return t >= from * 86400 + 3600 && t < to * 86400 + 3600;
	case AU:
	case NZ:
		if (y < 1990)
			return 0;
		if (z->rule == NZ)
			from = y >= 2007 ? sunday_from(y, 9, 24) :
				sunday_from(y, 10, 1);
		else
			from = y >= 2008 ? sunday_from(y, 10, 1) :
				sunday_from(y, 10, 25);
		to = y >= 2008 ? sunday_from(y, 4, 1) : z->rule == NZ ?
			sunday_from(y, 3, 15) : sunday_from(y, 3, 25);
		return t >= from * 86400 + 7200 - std ||
			t < to * 86400 + 7200 - std;
	default:
		return 0;
	}
}

static int offset_at(const struct zone *z, int64_t t)
{
	return z->std + (summer(z, t) ? 60 : 0);
}

/* exported interface documented in timezone.h */
void vita_zone_find(const char *name, int64_t now, int offset,
		    const char *lang)
{
	const size_t n = sizeof(zones) / sizeof(zones[0]);
	char two[3] = "";
	size_t i;

	the_zone = NULL;
	if (name != NULL) {
		if (strcmp(name, "Etc/UTC") == 0)
			name = "UTC";
		for (i = 0; i < n && the_zone == NULL; i++)
			if (strcmp(zones[i].name, name) == 0)
				the_zone = &zones[i];
		return;
	}
	if (lang != NULL && lang[0] != '\0' && lang[1] != '\0')
		memcpy(two, lang, 2);
	for (i = 0; i < n; i++) {
		if (offset_at(&zones[i], now) != offset)
			continue;
		if (two[0] != '\0' && strstr(zones[i].langs, two) != NULL) {
			the_zone = &zones[i];
			return;
		}
		if (the_zone == NULL)
			the_zone = &zones[i];
	}
}

/* exported interface documented in timezone.h */
const char *vita_zone_name(void)
{
	return the_zone != NULL ? the_zone->name : NULL;
}

/* exported interface documented in timezone.h */
int vita_zone_offset(int64_t t)
{
	return offset_at(the_zone, t);
}

/* exported interface documented in timezone.h */
const char *vita_zone_called(int64_t t)
{
	return summer(the_zone, t) ? the_zone->summer : the_zone->is;
}
