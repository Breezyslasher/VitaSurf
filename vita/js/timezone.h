/*
 * The time zone dates are in (VitaSurf): its name for Intl, and for a time its
 * offset and what it is called then.
 *
 * The Vita's system knows the offset its clock has now and nothing else:
 * its localtime gives every date of the year that one, an hour wrong for half
 * of them where summer time is kept, and Intl could only call the zone
 * "Etc/GMT+5".
 */
#ifndef VITA_TIMEZONE_H
#define VITA_TIMEZONE_H

#include <stdint.h>

/**
 * Find the zone.
 *
 * \param name    its name, where the system says it, or NULL
 * \param now     the time, in seconds since 1970
 * \param offset  what the clock is ahead of UTC now, in minutes
 * \param lang    the user's language, two letters first, or NULL
 */
void vita_zone_find(const char *name, int64_t now, int offset,
		    const char *lang);

/** The zone's name, or NULL when none was found. */
const char *vita_zone_name(void);

/** What it is ahead of UTC at a time, in minutes. Only with a zone found. */
int vita_zone_offset(int64_t t);

/** What it is called then, as "Eastern Standard Time". */
const char *vita_zone_called(int64_t t);

#endif
