/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A blocklist of ad, tracking and bot-detection hosts (VitaSurf).
 *
 * These hosts serve no part of a page a reader looks at: advertising
 * networks, analytics beacons and the obfuscated "bot defence" scanners
 * that run a block list over every advert. On a phone or a PC they are an
 * annoyance; on the Vita's one slow core they are the difference between a
 * page that loads and one whose script runs for minutes. The site test's
 * profiles put one such scanner (webcontentassessor) at 61% of ESPN's
 * script and 26% of the BBC's, and PerimeterX (px-cloud) close behind.
 *
 * Blocking them at the DNS resolver (vita_resolve.c), as a network-wide
 * blocker would, fails the fetch at once: the <script> hears error, the
 * page carries on, and the heavy code never downloads or runs. Nothing
 * that serves content, a font, a login (reCAPTCHA) or a video is here.
 *
 * Each entry matches a host that equals it or ends in "." + it, so
 * "doubleclick.net" blocks "stats.g.doubleclick.net" too. Keep it sorted
 * for the reader; the match is a plain scan, run once per host before the
 * answer is cached.
 */
#ifndef VITASURF_BLOCKLIST_H
#define VITASURF_BLOCKLIST_H

#include <stdbool.h>
#include <string.h>

static const char *const vita_blocked_hosts[] = {
	"2o7.net",			/* Adobe Analytics */
	"33across.com",
	"addthis.com",
	"adnxs.com",			/* AppNexus */
	"adsafeprotected.com",
	"adservice.google.com",
	"adsrvr.org",			/* The Trade Desk */
	"adsystem.com",
	"amazon-adsystem.com",
	"bidswitch.net",
	"bluekai.com",
	"branch.io",
	"casalemedia.com",
	"chartbeat.com",
	"chartbeat.net",
	"cloudflareinsights.com",	/* RUM beacon */
	"criteo.com",
	"criteo.net",
	"crwdcntrl.net",		/* Lotame */
	"demdex.net",			/* Adobe Audience Manager */
	"doubleclick.net",
	"doubleverify.com",
	"fullstory.com",
	"google-analytics.com",
	"googlesyndication.com",
	"googletagmanager.com",
	"googletagservices.com",
	"hotjar.com",
	"krxd.net",			/* Salesforce DMP */
	"moatads.com",
	"mouseflow.com",
	"mparticle.com",
	"newrelic.com",
	"nr-data.net",			/* New Relic beacon */
	"omtrdc.net",			/* Adobe Analytics */
	"outbrain.com",
	"perimeterx.net",
	"px-cloud.net",			/* PerimeterX bot defence */
	"pubmatic.com",
	"quantcount.com",
	"quantserve.com",
	"rubiconproject.com",
	"scorecardresearch.com",
	"segment.com",
	"segment.io",
	"serving-sys.com",		/* Sizmek */
	"sharethis.com",
	"taboola.com",
	"webcontentassessor.com",	/* the ad-block-list scanner */
};

/** Whether a host is on the ad and tracking blocklist. */
static inline bool vita_host_blocked(const char *host)
{
	size_t n, hl, i;

	if (host == NULL)
		return false;
	hl = strlen(host);
	n = sizeof(vita_blocked_hosts) / sizeof(vita_blocked_hosts[0]);
	for (i = 0; i < n; i++) {
		const char *d = vita_blocked_hosts[i];
		size_t dl = strlen(d);

		if (hl < dl)
			continue;
		/* host == d, or host ends in ".d" */
		if (strcasecmp(host + hl - dl, d) == 0 &&
		    (hl == dl || host[hl - dl - 1] == '.'))
			return true;
	}
	return false;
}

#endif
