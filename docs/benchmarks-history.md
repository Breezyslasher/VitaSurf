# Benchmarks, run by run

Every run as it was written down, oldest first, with what was found in each. The
newest results and the trend are in [benchmarks.md](benchmarks.md).

Measured page load times on real hardware, against the browser Sony
shipped with the console. Both run on the same device over the same
network, so the comparison is fair even though the timings are taken by
hand.

Method: time from committing the URL to the page being readable, then
read `ux0:data/VitaSurf/log.txt` for the breakdown VitaSurf reports.

| Page | Sony's browser | VitaSurf | VitaSurf build |
|---|---|---|---|
| `en.wikipedia.org/wiki/PlayStation_Vita` | 13 s | 27 s | 101 |
| `m.youtube.com` search results | 20 s | not measured | |

Notes on the two pages above.

The Wikipedia article is the main target. Sony's browser fetches the
desktop site and lays out the infobox table and images correctly, so it
is not winning by rendering something simpler. The gap is speed, not
capability.

YouTube is a single page application, which `CLAUDE.md` lists as a
non-goal. VitaSurf used to decline any script over `SCRIPT_MAX_BYTES`,
which was two megabytes, naming YouTube's bundle as the reason. That
limit was set before there was any measurement of what compiling costs.
The Wikipedia load measures it: 1054 KB of script compiled in 1925 ms,
so 1.8 ms per KB on the device. At that rate the limit was rejecting
bundles that would have compiled in a handful of seconds, on a load
already taking twenty seven, and a skipped bundle leaves a blank page.
The limit is now eight megabytes, which is about fifteen seconds of
compiling at the worst case, and any script over 256 KB is logged with
its size and compile time whether or not verbose logging is on.

## Where a Wikipedia load goes (build 101, hardware)

```
page: https://en.wikipedia.org/wiki/PlayStation_Vita loaded in 27011 ms
page: of that, html parse 1665 ms, css 222 ms, images 558 ms,
      boxes and styles 8053 ms, layout 6462 ms
qjs: load event, 8 scripts of 1054 KB compiled in 1925 ms, ran in 145 ms
```

Building the box tree and selecting styles is 8.1 s and layout is 6.5 s:
between them 54 percent of the load. Script is 2.1 s, under 8 percent,
and nearly all of that is compiling rather than running. Parsing, CSS
and images together are 2.4 s. The 8.5 s the total exceeds the sum is
network and scheduler.

This overturns the earlier guess that most of the load was network
time. Box construction and layout are where the load is, so that is
where a faster load has to come from; a JavaScript bytecode cache would
be spending effort on the smallest of the three.

## Two more pages, measured on hardware (build 103)

```
page: https://www.youtube.com/ loaded in 42918 ms
page: of that, html parse 801 ms, css 39 ms, images 0 ms,
      boxes and styles 80 ms, layout 20 ms
qjs: skipping 10509 KB script (limit 8192 KB): .../kevlar_base_module...
qjs: 42 scripts of 1073 KB compiled in 943 ms, ran in 61 ms

page: https://github.com/ loaded in 20903 ms
page: of that, html parse 144 ms, css 738 ms, images 221 ms,
      boxes and styles 3578 ms, layout 2086 ms
qjs: 8 scripts of 2209 KB compiled in 5 ms, ran in 2 ms
```

Neither is limited by the same thing as Wikipedia. YouTube spends almost
nothing on boxes and layout because without its application bundle there
is nearly nothing to lay out, and the 43 seconds is fetching 42 scripts
over the network. Its desktop bundle is 10509 KB, which is where the
sixteen megabyte script ceiling comes from.

GitHub compiled 2209 KB in 5 ms because almost none of it compiled at
all: its scripts are ES modules, and export and import are syntax errors
in a classic script. Those five milliseconds are five failed parses.

## The site test, build 739 (hardware, 2026-10-16)

The Start menu's Site test loaded 27 public sites in turn, each given 60 s,
with the cache off and JavaScript on. 22 loaded, with a median of 13.0 s,
and 17 inside the 20 s goal; 5 did not finish in 60 s; none crashed. The
times are from the window starting to load until it stopped. The parts
overlap and leave out network waits, so they do not add up to the total.

| Site | Load (s) | Script | Layout | Styles | HTML parse | CSS | Images | Drawing |
|---|---|---|---|---|---|---|---|---|
| lite.cnn.com | 1.2 | 231 | 14 | 43 | 105 | 74 | 0 | 0 |
| www.w3.org | 1.8 | 158 | 181 | 87 | 25 | 172 | 0 | 0 |
| archive.org | 1.9 | 37 | 0 | 0 | 26 | 3 | 0 | 0 |
| www.bing.com | 2.2 | 573 | 10 | 27 | 74 | 140 | 0 | 1 |
| www.wikipedia.org | 2.4 | 264 | 168 | 204 | 274 | 84 | 0 | 0 |
| www.google.com | 3.1 | 864 | 12 | 50 | 54 | 126 | 1 | 21 |
| developer.mozilla.org/en-US/ | 5.4 | 983 | 92 | 294 | 56 | 216 | 1 | 12 |
| news.ycombinator.com | 6.1 | 91 | 89 | 338 | 160 | 23 | 17 | 27 |
| www.weather.gov | 8.1 | 5032 | 56 | 204 | 37 | 399 | 3 | 50 |
| www.imdb.com | 8.4 | 1458 | 1389 | 0 | 24 | 1 | 876 | 98 |
| www.craigslist.org | 8.9 | 3349 | 54 | 456 | 48 | 449 | 0 | 41 |
| www.apple.com | 13.0 | 7995 | 389 | 974 | 88 | 884 | 111 | 337 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 14.7 | 9208 | 1183 | 2897 | 1609 | 477 | 82 | 130 |
| www.theguardian.com/international | 15.5 | 1615 | 1514 | 3599 | 71 | 772 | 47 | 49 |
| github.com/vitasdk | 16.1 | 4575 | 1004 | 1950 | 74 | 2991 | 13 | 27 |
| duckduckgo.com | 17.8 | 12595 | 484 | 949 | 60 | 656 | 28 | 11 |
| www.amazon.com | 19.9 | 9502 | 461 | 1115 | 64 | 2822 | 307 | 311 |
| www.espn.com | 35.3 | 22670 | 533 | 1201 | 118 | 2699 | 177 | 122 |
| stackoverflow.com/questions | 40.0 | 19732 | 594 | 1647 | 81 | 1832 | 175 | 248 |
| www.youtube.com | 40.1 | 16915 | 38 | 210 | 57 | 4813 | 2 | 12 |
| www.cnn.com | 45.8 | 21797 | 4419 | 7151 | 3457 | 3082 | 66 | 191 |
| old.reddit.com/r/vita/ | 57.8 | 19104 | 27 | 210 | 130 | 4229 | 507 | 1772 |
| www.reddit.com/r/vita/ | over 60 | | | | | | | |
| www.bbc.com/news | over 60 | | | | | | | |
| www.nytimes.com | over 60 | | | | | | | |
| www.npr.org | over 60 | | | | | | | |
| www.ebay.com | over 60 | | | | | | | |

The parts are in milliseconds.

The five that ran out of time were loaded again by hand after the run:

| Site | Loaded by hand | What held it |
|---|---|---|
| www.reddit.com | 52.9 s | sent on to old.reddit's login page, slow in its own right |
| www.bbc.com | 57.7 s | script, in the page and its frames, and many large STYLE elements |
| www.nytimes.com | captcha at 25.8 s | DataDome's slider check, which needs a press and a drag (drags reach the page from build 745) |
| www.npr.org | 71.7 s, then 15.6 s and 24.1 s | its consent page first; near the goal once past it |
| www.ebay.com | 90.4 s | its sensor script, then redraws of 0.4 to 0.9 s each second |

### Sites retired from the run

The eleven above 8.9 s and below are well inside the goal and leave the
run, with the figures above as their last measurement: lite.cnn.com,
www.w3.org, archive.org, www.bing.com, www.wikipedia.org, www.google.com,
developer.mozilla.org, news.ycombinator.com, www.weather.gov,
www.imdb.com and www.craigslist.org. Eleven new sites take their places,
for frameworks and page shapes the run did not cover; none could be
checked from where the list was made, so any that shows a login wall or a
bot check should be swapped for another. They are the built-in list from
build 747, which is written to `ux0:data/VitaSurf/sitetest.txt` only when
that file is missing, so a console with the old file needs this one copied
over it (or the old file deleted):

```
https://en.m.wikipedia.org/wiki/PlayStation_Vita
https://duckduckgo.com/
https://old.reddit.com/r/vita/
https://www.reddit.com/r/vita/
https://www.bbc.com/news
https://www.cnn.com/
https://www.theguardian.com/international
https://www.nytimes.com/
https://www.npr.org/
https://github.com/vitasdk
https://stackoverflow.com/questions
https://www.amazon.com/
https://www.ebay.com/
https://www.youtube.com/
https://www.espn.com/
https://www.apple.com/
https://www.yahoo.com/
https://www.theverge.com/
https://www.washingtonpost.com/
https://medium.com/
https://www.twitch.tv/
https://x.com/
https://www.target.com/
https://weather.com/
https://www.fandom.com/
https://www.pinterest.com/
https://open.spotify.com/
```

## The site test, build 762 (hardware, 2026-10-17)

The same run on the list above, the cache off and JavaScript on. 19 of 27
loaded, with a median of 23.5 s, and 6 inside the 20 s goal; 8 did not
finish in 60 s; none crashed. The eleven new sites are slower than the
eleven they replaced, which is why the median rose from 13.0 s.

| Site | Load (s) | Script | Layout | Styles | HTML parse | CSS | Images | Drawing |
|---|---|---|---|---|---|---|---|---|
| x.com | 7.2 | 86 | 2606 | 1617 | 54 | 646 | 27 | 276 |
| weather.com | 12.2 | 4251 | 332 | 963 | 206 | 869 | 59 | 206 |
| www.apple.com | 12.9 | 7444 | 577 | 1008 | 93 | 972 | 266 | 358 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 14.3 | 8904 | 1226 | 2957 | 1571 | 460 | 89 | 95 |
| github.com/vitasdk | 15.2 | 4567 | 1305 | 2301 | 58 | 2919 | 24 | 26 |
| duckduckgo.com | 17.9 | 12515 | 476 | 1140 | 49 | 668 | 16 | 26 |
| www.nytimes.com | 21.6 | 15340 | 9 | 103 | 55 | 44 | 0 | 12 |
| www.yahoo.com | 22.6 | 10383 | 1298 | 747 | 133 | 1832 | 40 | 103 |
| www.theguardian.com/international | 23.4 | 2587 | 1013 | 3958 | 76 | 758 | 29 | 4299 |
| www.pinterest.com | 23.5 | 16452 | 1 | 15 | 287 | 767 | 0 | 188 |
| www.amazon.com | 29.3 | 18830 | 452 | 950 | 44 | 2811 | 72 | 88 |
| open.spotify.com | 29.8 | 21084 | 1684 | 1123 | 88 | 902 | 713 | 212 |
| old.reddit.com/r/vita/ | 30.2 | 17659 | 27 | 271 | 84 | 4926 | 93 | 275 |
| stackoverflow.com/questions | 38.6 | 19622 | 596 | 1598 | 62 | 1627 | 176 | 199 |
| www.fandom.com | 39.7 | 21144 | 374 | 1042 | 199 | 2018 | 699 | 978 |
| www.youtube.com | 40.4 | 16955 | 119 | 795 | 126 | 4154 | 1 | 88 |
| www.cnn.com | 40.9 | 25780 | 3862 | 5069 | 399 | 3232 | 49 | 155 |
| www.espn.com | 46.7 | 32047 | 450 | 693 | 108 | 2715 | 196 | 537 |
| www.target.com | 56.7 | 35985 | 513 | 958 | 265 | 1874 | 316 | 101 |
| www.reddit.com/r/vita/ | over 60 | | | | | | | |
| www.bbc.com/news | over 60 | | | | | | | |
| www.npr.org | over 60 | | | | | | | |
| www.ebay.com | over 60 | | | | | | | |
| www.theverge.com | over 60 | | | | | | | |
| www.washingtonpost.com | over 60 | | | | | | | |
| medium.com | over 60 | | | | | | | |
| www.twitch.tv | over 60 | | | | | | | |

The parts are in milliseconds.

Notes on the run:

- x.com's 7.2 s is not a load of its app: it served nine scripts of 7 KB
  in all, the page it gives a browser it does not run its app in.
- old.reddit.com ended at its login page (`/login/?reason=lor2`), so its
  figures are the login page's.
- The Guardian's 4.3 s of drawing is redraws while it loaded, 60 to 130
  in each of the log's draw reports, each a small part of the screen.
- Wikipedia's script figure holds a 4 s timer whose geometry reads
  (`win_vita_box`, 3987 ms in 8) waited on the layout they need: that is
  box and layout time counted as script.
- The Verge, the Washington Post, Target, Pinterest and Spotify logged
  React's hydration errors (#418, #423, #425), where React gives up on the
  server's HTML and renders the page again in script; the Washington
  Post's timer that did so ran 49 s.
- ESPN's handlers for a socket message and a fetch ran 71 s and 160 s
  after its load, and held the next site; build 763 keeps an event's
  fields off its own keys, which those handlers searched through.

### Sites retired from the run

x.com is the one site under 10 s, and it leaves the run with the figures
above as its last measurement, since what it served was not its app.
www.msn.com takes its place: its front page is built from web components
(Microsoft's FAST), a kind of page the run did not cover. As before, the
built-in list is written to `ux0:data/VitaSurf/sitetest.txt` only when
that file is missing, so a console with the old file needs this one copied
over it (or the old file deleted):

```
https://en.m.wikipedia.org/wiki/PlayStation_Vita
https://duckduckgo.com/
https://old.reddit.com/r/vita/
https://www.reddit.com/r/vita/
https://www.bbc.com/news
https://www.cnn.com/
https://www.theguardian.com/international
https://www.nytimes.com/
https://www.npr.org/
https://github.com/vitasdk
https://stackoverflow.com/questions
https://www.amazon.com/
https://www.ebay.com/
https://www.youtube.com/
https://www.espn.com/
https://www.apple.com/
https://www.yahoo.com/
https://www.theverge.com/
https://www.washingtonpost.com/
https://medium.com/
https://www.twitch.tv/
https://www.msn.com/
https://www.target.com/
https://weather.com/
https://www.fandom.com/
https://www.pinterest.com/
https://open.spotify.com/
```

## The site test, build 921 (hardware, 2026-12-15)

The same run, the cache off and JavaScript on. 22 of 27 loaded, with a
median of 21.8 s, and 11 inside the 20 s goal; 5 did not finish in 60 s;
none crashed. The console's `sitetest.txt` still had x.com, so the run
loaded it and not www.msn.com. Build 920, the build before, loaded 20 with
a median of 20.8 s and 10 inside the goal; the median rose because NPR and
ESPN, which did not finish in build 920, now finish at 52 s and 38 s.

| Site | Load (s) | Script | Layout | Styles | HTML parse | CSS | Images | Drawing |
|---|---|---|---|---|---|---|---|---|
| x.com | 2.3 | 105 | 132 | 159 | 64 | 564 | 14 | 118 |
| stackoverflow.com/questions | 3.5 | 2091 | 0 | 0 | 57 | 15 | 0 | 0 |
| www.apple.com | 10.4 | 6613 | 647 | 541 | 263 | 852 | 22 | 1081 |
| www.youtube.com | 12.0 | 965 | 628 | 172 | 175 | 3856 | 3 | 68 |
| duckduckgo.com | 12.3 | 8912 | 380 | 392 | 41 | 250 | 16 | 15 |
| www.yahoo.com | 12.3 | 5650 | 0 | 26 | 372 | 903 | 1 | 2 |
| old.reddit.com/r/vita/ | 13.6 | 7926 | 37 | 253 | 166 | 1173 | 1 | 52 |
| github.com/vitasdk | 13.8 | 4193 | 299 | 861 | 366 | 2549 | 82 | 0 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 15.3 | 5415 | 2304 | 4384 | 912 | 368 | 95 | 309 |
| www.fandom.com | 18.8 | 12991 | 326 | 758 | 115 | 114 | 4 | 1987 |
| open.spotify.com | 18.9 | 11846 | 865 | 460 | 331 | 416 | 60 | 1453 |
| www.amazon.com | 21.8 | 10796 | 452 | 538 | 242 | 1356 | 18 | 1764 |
| www.theguardian.com/international | 23.6 | 11031 | 884 | 53 | 872 | 738 | 30 | 156 |
| www.reddit.com/r/vita/ | 27.5 | 20073 | 117 | 1064 | 465 | 1170 | 5 | 1 |
| www.target.com | 28.3 | 21030 | 400 | 728 | 390 | 1127 | 18 | 121 |
| www.washingtonpost.com | 30.9 | 13525 | 1299 | 3077 | 1099 | 1034 | 291 | 222 |
| medium.com | 31.3 | 23531 | 36 | 120 | 151 | 487 | 1 | 83 |
| www.pinterest.com | 31.5 | 21477 | 259 | 578 | 506 | 1144 | 31 | 91 |
| www.nytimes.com | 34.8 | 17632 | 324 | 2817 | 1195 | 1158 | 2 | 28 |
| www.espn.com | 37.5 | 25939 | 567 | 636 | 420 | 2969 | 8 | 163 |
| www.npr.org | 52.5 | 33536 | 2008 | 1356 | 1056 | 1646 | 190 | 838 |
| www.cnn.com | 52.7 | 24877 | 2955 | 2106 | 5577 | 3183 | 90 | 863 |
| www.bbc.com/news | over 60 | | | | | | | |
| www.ebay.com | over 60 | | | | | | | |
| www.theverge.com | over 60 | | | | | | | |
| www.twitch.tv | over 60 | | | | | | | |
| weather.com | over 60 | | | | | | | |

The parts are in milliseconds.

Notes on the run:

- Build 921 is the first with curl on a thread of its own (patch 0637).
  The network work left on the main thread came to about 15 s over the
  run, where build 920's had been about 106 s (the pumps inside script
  and style sheet parses 69.7 s, the fetcher's polls 36.8 s). Against
  build 920: old.reddit 19.2 to 13.6 s, reddit 32.2 to 27.5 s, the
  Guardian 26.5 to 23.6 s, the New York Times 40.1 to 34.8 s, YouTube
  17.4 to 12.0 s, the Washington Post 37.4 to 30.9 s, Yahoo 15.3 to
  12.3 s and Pinterest 37.5 to 31.5 s. The small style sheets that had
  taken over a second to parse, a pump inside each doing a TLS
  handshake's work, are gone from the slow lines.
- Fandom went from 8.5 to 18.8 s. Both runs were served Cloudflare's
  challenge, and this time its script ran some 10 s. Pinterest and Stack
  Overflow were served it too.
- What holds the five that did not finish is script. BBC's 41 s is mostly
  styled-components, 15% of it one string hash a character at a time.
  Over half of eBay's is its sensor script, which hashes strings with a
  state machine whose every step is a small method call.
- Wikipedia ended at the desktop article, where the mobile address sends
  it, and old.reddit at its login page, so their figures are those pages'.
- x.com again served nine scripts of 16 KB in all, not its app.

## The site test, build 1134 (hardware, 2026-12-23)

The same run and the same `sitetest.txt` as build 921's, the cache off and
JavaScript on. 23 of 27 loaded, with a median of 14.7 s, and 16 inside the
20 s goal; 4 did not finish in 60 s; none crashed. Build 921 loaded 22,
with a median of 21.8 s and 11 inside the goal.

| Site | Load (s) | Script | Layout | Styles | HTML parse | CSS | Images | Drawing | Prelude |
|---|---|---|---|---|---|---|---|---|---|
| stackoverflow.com/questions | 1.2 | 7 | 0 | 54 | 21 | 15 | 0 | 3 | 328 |
| www.fandom.com | 1.3 | 4 | 0 | 32 | 15 | 15 | 0 | 3 | 313 |
| x.com | 1.9 | 21 | 20 | 129 | 20 | 650 | 10 | 38 | 304 |
| old.reddit.com/r/vita/ | 7.5 | 3516 | 21 | 207 | 124 | 1056 | 3 | 65 | 790 |
| www.youtube.com | 8.3 | 1529 | 33 | 299 | 73 | 683 | 1 | 93 | 374 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 10.4 | 572 | 993 | 2319 | 950 | 242 | 69 | 73 | 1298 |
| www.target.com | 11.0 | 1513 | 294 | 828 | 443 | 1166 | 6 | 460 | 317 |
| www.espn.com | 11.8 | 2210 | 319 | 563 | 253 | 3004 | 6 | 1256 | 313 |
| duckduckgo.com | 12.8 | 7603 | 668 | 1830 | 21 | 283 | 220 | 365 | 698 |
| www.amazon.com | 13.0 | 5881 | 234 | 1077 | 248 | 1416 | 5 | 1016 | 384 |
| www.apple.com | 14.1 | 6914 | 306 | 658 | 521 | 1270 | 47 | 3256 | 283 |
| open.spotify.com | 14.7 | 7689 | 282 | 416 | 192 | 446 | 40 | 280 | 626 |
| github.com/vitasdk | 14.9 | 3866 | 410 | 1269 | 379 | 3240 | 44 | 90 | 388 |
| www.washingtonpost.com | 16.9 | 9628 | 377 | 1693 | 1004 | 1108 | 5 | 210 | 939 |
| medium.com | 17.5 | 11419 | 41 | 73 | 172 | 144 | 0 | 67 | 1281 |
| www.reddit.com/r/vita/ | 19.3 | 12875 | 247 | 2074 | 397 | 885 | 71 | 371 | 820 |
| www.nytimes.com | 27.2 | 10071 | 1180 | 6733 | 908 | 1642 | 22 | 194 | 865 |
| www.pinterest.com | 34.0 | 19824 | 289 | 843 | 498 | 1843 | 38 | 193 | 1945 |
| www.theguardian.com/international | 36.8 | 16576 | 2868 | 10174 | 1091 | 1402 | 64 | 527 | 1940 |
| www.bbc.com/news | 39.7 | 23179 | 533 | 306 | 302 | 397 | 104 | 254 | 279 |
| www.cnn.com | 42.4 | 20477 | 686 | 3388 | 194 | 3205 | 35 | 987 | 1177 |
| www.npr.org | 44.2 | 27641 | 1326 | 1659 | 1193 | 2594 | 112 | 390 | 1375 |
| www.ebay.com | 61.2 | 44170 | 2530 | 3513 | 604 | 1820 | 201 | 1291 | 422 |
| www.yahoo.com | over 60 | | | | | | | | |
| www.theverge.com | over 60 | | | | | | | | |
| www.twitch.tv | over 60 | | | | | | | | |
| weather.com | over 60 | | | | | | | | |

The parts are in milliseconds; the prelude is the browser's own script,
run in each new page and frame.

### Six runs side by side

The whole test has been run six times on builds 1107 to 1134. A single run
says little about a site near the edge, so here are all six, in seconds.
A difference between two of them is not always the build's doing: what a
site serves, and the order it comes in, differs from run to run.

| Site | 1107 | 1113 | 1114 | 1115 | 1132 | 1134 |
|---|---|---|---|---|---|---|
| stackoverflow.com/questions | 1.3 | 1.4 | 1.3 | 1.3 | 1.4 | 1.2 |
| www.fandom.com | 18.0 | 1.2 | 3.0 | 1.7 | 1.7 | 1.3 |
| x.com | 4.1 | 2.3 | 2.4 | 1.8 | 2.2 | 1.9 |
| old.reddit.com/r/vita/ | 4.5 | 5.1 | 7.6 | 5.7 | 7.3 | 7.5 |
| www.youtube.com | 7.3 | 13.2 | 15.0 | 11.8 | 19.9 | 8.3 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 10.5 | 10.7 | 10.6 | 10.6 | 9.8 | 10.4 |
| www.target.com | 12.5 | 10.3 | 12.2 | 10.9 | 10.3 | 11.0 |
| www.espn.com | 8.2 | 9.3 | 10.8 | 8.5 | 10.8 | 11.8 |
| duckduckgo.com | 12.9 | 12.8 | 12.8 | 13.0 | 12.5 | 12.8 |
| www.amazon.com | 14.2 | 13.4 | 15.0 | 14.7 | 13.3 | 13.0 |
| www.apple.com | 11.4 | 11.4 | over 60 | 10.9 | 11.1 | 14.1 |
| open.spotify.com | 16.0 | 16.1 | 14.5 | 14.2 | 14.0 | 14.7 |
| github.com/vitasdk | 13.4 | 12.9 | 15.0 | 14.2 | 14.3 | 14.9 |
| www.washingtonpost.com | 20.1 | over 60 | 19.8 | 20.5 | 29.0 | 16.9 |
| medium.com | 12.2 | 13.4 | 15.1 | 12.3 | 11.3 | 17.5 |
| www.reddit.com/r/vita/ | 6.9 | 7.0 | 6.0 | 22.3 | 6.5 | 19.3 |
| www.nytimes.com | 23.0 | 26.2 | over 60 | 22.8 | 22.6 | 27.2 |
| www.pinterest.com | 35.3 | over 60 | 34.8 | 32.1 | 32.0 | 34.0 |
| www.theguardian.com/international | 35.0 | 36.4 | 14.3 | 31.3 | 34.4 | 36.8 |
| www.bbc.com/news | 56.4 | 34.6 | 40.1 | 56.1 | 41.9 | 39.7 |
| www.cnn.com | over 60 | over 60 | 55.0 | 51.5 | 42.0 | 42.4 |
| www.npr.org | over 60 | 46.9 | over 60 | 43.1 | over 60 | 44.2 |
| www.ebay.com | 38.9 | 69.9 | over 60 | 55.7 | 59.7 | 61.2 |
| www.yahoo.com | over 60 | over 60 | over 60 | over 60 | over 60 | over 60 |
| www.theverge.com | over 60 | over 60 | over 60 | over 60 | over 60 | over 60 |
| www.twitch.tv | over 60 | 16.9 | 65.2 | 65.2 | 17.4 | over 60 |
| weather.com | 7.0 | 11.0 | over 60 | 10.2 | 10.8 | over 60 |
| loaded | 22 | 22 | 20 | 25 | 24 | 23 |
| median (s) | 12.9 | 12.9 | 14.5 | 14.2 | 13.3 | 14.7 |
| inside 20 s | 16 | 17 | 16 | 15 | 17 | 16 |

Notes on the runs:

- weather.com and Twitch have two times each, some 10 or 17 s and some 60 s,
  in builds with nothing between them that would do it. The page's `load`
  event waits for what was asked for before it. In the short loads it fires
  as the page's own script ends; in the long ones something more was asked
  for by then (what, the log does not say), and then the advertisers' scripts, which come after the
  load in the short ones, are inside it: 25 s of script and 26 s of promise
  jobs on weather.com. With animations off the long load was as long (57.5
  against 58.4 s). reddit's 6 and 20 s may be the same; it has not been
  looked into.
- Build 1134 is the first to draw transitions and animations frame by
  frame, which is probably why the drawing of apple.com went from 1.3 to
  3.3 s and that of espn.com from 0.5 to 1.3 s.
- Yahoo and The Verge have finished in none of the six; Yahoo took 12.3 s in
  build 921.
- Stack Overflow, Fandom and x.com did not serve their own pages: the first
  two sent a page with next to no script in it, as they do to a browser they
  want to check, and x.com its page for a browser it does not run its app in.
  Without the three the median is 15.9 s.
- old.reddit.com ends at its login page and Wikipedia at the desktop
  article, as before.

## The site test, builds 1137 and 1140 (hardware, 2026-12-23)

The same list and settings as build 1134's. From these builds on a page's
timers run after whatever else is due, so that what the network brings no
longer waits behind them (patch 0829). In seconds:

| Site | 1134 | 1137 | 1140 |
|---|---|---|---|
| stackoverflow.com/questions | 1.2 | 1.2 | 1.4 |
| www.fandom.com | 1.3 | 1.0 | 1.5 |
| x.com | 1.9 | 1.9 | 2.1 |
| old.reddit.com/r/vita/ | 7.5 | 7.2 | 7.9 |
| www.espn.com | 11.8 | 9.2 | 8.0 |
| www.target.com | 11.0 | 10.8 | 10.4 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 10.4 | 10.6 | 10.7 |
| open.spotify.com | 14.7 | 10.7 | 11.2 |
| www.amazon.com | 13.0 | 11.3 | 13.1 |
| www.apple.com | 14.1 | 10.6 | 13.6 |
| medium.com | 17.5 | 13.2 | 14.5 |
| www.yahoo.com | over 60 | 15.3 | 14.7 |
| duckduckgo.com | 12.8 | 15.1 | 15.2 |
| github.com/vitasdk | 14.9 | 15.4 | 15.4 |
| www.youtube.com | 8.3 | 15.1 | 15.7 |
| www.reddit.com/r/vita/ | 19.3 | 5.7 | 19.0 |
| www.washingtonpost.com | 16.9 | 13.9 | 22.2 |
| www.pinterest.com | 34.0 | 22.5 | 27.0 |
| www.nytimes.com | 27.2 | 30.0 | 27.2 |
| www.ebay.com | 61.2 | 39.0 | 29.0 |
| www.theguardian.com/international | 36.8 | 28.6 | 29.9 |
| www.cnn.com | 42.4 | 34.8 | 40.8 |
| www.npr.org | 44.2 | 41.5 | 43.4 |
| weather.com | over 60 | 57.9 | 54.6 |
| www.bbc.com/news | 39.7 | 31.5 | over 60 |
| www.twitch.tv | over 60 | over 60 | over 60 |
| www.theverge.com | over 60 | over 60 | over 60 |
| loaded | 23 | 25 | 24 |
| median (s) | 14.7 | 13.9 | 15.2 |
| inside 20 s | 16 | 17 | 16 |

Notes on the runs:

- Yahoo finished in both, at about 15 s, where it had in none of the six runs
  before; eBay, Pinterest and Spotify were quicker in both than in most of
  those. The median did not move, as the sites around it do little after
  their own script ends.
- Build 1140 says when each page's load event came, which is what a browser
  calls loaded; the times above go on until nothing is being fetched. BBC's
  came at 39.9 s, The Verge's at 41.1 s and Twitch's at 55.1 s, though none
  of the three was done in 60 s. Amazon's came at 8.8 s of its 13.1 s. For
  nine sites it came after the load had ended, as the event waits for a
  page's frames, and is not known.
- Build 1137 refused the pictures of inline SVGs on sites whose policy allows
  no data: images, and so did 1140; build 1141 draws them.

## The site test, build 1145 (hardware, 2026-12-23)

The same list and settings as build 1140's. In seconds, with when the page's
load event came where it came during the load:

| Site | 1140 | 1145 | its load event |
|---|---|---|---|
| www.fandom.com | 1.5 | 1.8 | 1.8 |
| stackoverflow.com/questions | 1.4 | 1.3 | 1.3 |
| x.com | 2.1 | 2.0 | 2.0 |
| weather.com | 54.6 | 6.1 | 5.9 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 10.7 | 9.8 | 9.7 |
| www.espn.com | 8.0 | 10.0 | - |
| www.amazon.com | 13.1 | 10.0 | - |
| www.target.com | 10.4 | 10.4 | 10.4 |
| open.spotify.com | 11.2 | 10.9 | 10.9 |
| medium.com | 14.5 | 12.4 | 12.4 |
| old.reddit.com/r/vita/ | 7.9 | 13.6 | 8.3 |
| www.youtube.com | 15.7 | 13.6 | - |
| www.washingtonpost.com | 22.2 | 13.8 | - |
| www.apple.com | 13.6 | 14.1 | 11.5 |
| duckduckgo.com | 15.2 | 15.3 | 14.4 |
| www.yahoo.com | 14.7 | 15.4 | 15.4 |
| github.com/vitasdk | 15.4 | 15.7 | 15.7 |
| www.reddit.com/r/vita/ | 19.0 | 18.9 | 18.7 |
| www.theverge.com | over 60 | 25.0 | 24.9 |
| www.nytimes.com | 27.2 | 29.7 | - |
| www.theguardian.com/international | 29.9 | 29.8 | - |
| www.pinterest.com | 27.0 | 32.8 | 32.7 |
| www.cnn.com | 40.8 | 40.8 | - |
| www.ebay.com | 29.0 | 41.0 | 36.2 |
| www.npr.org | 43.4 | 50.1 | 43.5 |
| www.twitch.tv | over 60 | 57.8 | 53.3 |
| www.bbc.com/news | over 60 | over 60 | - |
| loaded | 24 | 26 | |
| median (s) | 15.2 | 14.1 | 12.4 |
| inside 20 s | 16 | 18 | |

Notes on the run:

- The Verge and Twitch finished, which neither had in the three runs before,
  and nothing crashed. One run says little of any one site: eBay, Pinterest
  and NPR were slower.
- weather.com's 6.1 s is not like for like. Nothing was being fetched for a
  moment and the load was called done with 2691 elements; the page went on to
  its usual 7000 after it.

## The site test with the JIT off and on (hardware, 2026-12-24)

The same list and settings as build 1145's, run twice on one build, `claude17`,
with "Machine code for scripts" off and then on, each from a fresh start. It is
a local build of a test session's, by its notes the branch at `336b0fe` with the
late style sheet fix. In seconds, the load and the part of it that was script:

| Site | 1145 | JIT off | JIT on | script, off | script, on |
|---|---|---|---|---|---|
| stackoverflow.com/questions | 1.3 | 1.5 | 1.3 | 0.0 | 0.0 |
| www.fandom.com | 1.8 | 2.3 | 2.0 | 0.0 | 0.2 |
| x.com | 2.0 | 2.5 | 2.7 | 0.1 | 0.5 |
| www.reddit.com/r/vita/ | 18.9 | 6.0 | 6.1 | 2.6 | 2.6 |
| www.espn.com | 10.0 | 8.4 | 7.8 | 1.8 | 2.2 |
| old.reddit.com/r/vita/ | 13.6 | 8.6 | 17.3 | 3.6 | 8.7 |
| weather.com | 6.1 | 9.6 | 59.7 | 3.0 | 20.4 |
| www.target.com | 10.4 | 9.7 | 10.4 | 1.8 | 1.9 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 9.8 | 10.9 | 10.9 | 0.9 | 0.9 |
| www.youtube.com | 13.6 | 11.2 | 6.2 | 2.3 | 1.3 |
| www.amazon.com | 10.0 | 11.4 | 10.6 | 5.6 | 4.8 |
| www.apple.com | 14.1 | 13.0 | 10.2 | 7.3 | 6.5 |
| medium.com | 12.4 | 14.4 | 11.1 | 8.9 | 7.4 |
| duckduckgo.com | 15.3 | 14.9 | 15.9 | 9.3 | 9.8 |
| www.yahoo.com | 15.4 | 15.0 | 18.6 | 4.4 | 6.0 |
| github.com/vitasdk | 15.7 | 15.1 | 15.3 | 4.1 | 4.3 |
| open.spotify.com | 10.9 | 15.3 | 11.7 | 7.7 | 4.9 |
| www.washingtonpost.com | 13.8 | 16.4 | froze | 8.7 | |
| www.theguardian.com/international | 29.8 | 16.7 | 29.4 | 3.9 | 14.1 |
| www.nytimes.com | 29.7 | 24.2 | 29.4 | 5.8 | 9.7 |
| www.pinterest.com | 32.8 | 32.3 | 24.2 | 18.0 | 14.2 |
| www.ebay.com | 41.0 | 42.5 | 24.8 | 32.2 | 16.7 |
| www.npr.org | 50.1 | 43.2 | 34.3 | 26.9 | 20.0 |
| www.cnn.com | 40.8 | 44.2 | 43.0 | 24.7 | 24.4 |
| www.bbc.com/news | over 60 | 47.3 | 48.2 | 33.5 | 34.7 |
| www.twitch.tv | 57.8 | over 60 | 57.5 | | 23.7 |
| www.theverge.com | 25.0 | over 60 | over 60 | | |
| loaded | 26 | 25 | 25 | | |
| median (s) | 14.1 | 14.4 | 15.3 | | |
| inside 20 s | 18 | 19 | 16 | | |

Notes on the runs:

- One run each does not show the JIT making a page load faster or slower. Over
  the 24 sites that loaded both times, script took 208 s without it and 216 s
  with it, and it was less with it on 10 of them. The large differences are of
  pages that did different things: weather.com, The Guardian and old.reddit.com
  ran three times the script in one run that they did in the other, and eBay
  half. Sites whose script was much the same in both (CNN, BBC, DuckDuckGo,
  GitHub, Wikipedia) are within 6 per cent.
- The Washington Post froze the browser in the second run. Memory had run out,
  and the site test's stop for a script that holds the browser did not take:
  the error that cannot be caught had been replaced by one that can, for want
  of memory for its backtrace, and the page caught it for as long as it was
  left. The JIT is not the cause, and patch 0926 is the fix. The browser was
  started again and the last eight sites ran from there, with more memory free
  than they had in the first run.
- The heap's reserved size grows through a run to about 300 MB of its 307 in
  both, and does not shrink; what is in use goes up and down with the page, and
  was 90 to 180 MB short of it once most sites had loaded. The Washington Post
  ran out because The Verge's scripts were still whole beside its own: what a
  page leaves is freed between callbacks, and 7 s of script ran in one. It is
  freed from inside a script now when the heap runs short.

## The site test on da0c8d7 (hardware, 2026-12-24)

The same list and settings, JIT off, straight after the build was installed,
beside the run before it (`claude17`, JIT off):

| Site | claude17 | da0c8d7 | script, claude17 | script, da0c8d7 |
|---|---|---|---|---|
| stackoverflow.com/questions | 1.5 | 1.3 | 0.0 | 0.0 |
| x.com | 2.5 | 2.7 | 0.1 | 0.1 |
| www.fandom.com | 2.3 | 2.8 | 0.0 | 0.2 |
| old.reddit.com/r/vita/ | 8.6 | 8.9 | 3.6 | 2.8 |
| medium.com | 14.4 | 9.5 | 8.9 | 6.1 |
| www.espn.com | 8.4 | 9.7 | 1.8 | 2.5 |
| www.youtube.com | 11.2 | 10.0 | 2.3 | 2.1 |
| www.apple.com | 13.0 | 11.5 | 7.3 | 6.7 |
| open.spotify.com | 15.3 | 11.7 | 7.7 | 4.6 |
| www.target.com | 9.7 | 12.5 | 1.8 | 2.1 |
| www.amazon.com | 11.4 | 12.9 | 5.6 | 6.9 |
| github.com/vitasdk | 15.1 | 13.9 | 4.1 | 4.2 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 10.9 | 16.4 | 0.9 | 0.9 |
| duckduckgo.com | 14.9 | 16.5 | 9.3 | 9.6 |
| www.yahoo.com | 15.0 | 16.7 | 4.4 | 6.1 |
| www.theguardian.com/international | 16.7 | 17.8 | 3.9 | 4.1 |
| www.twitch.tv | over 60 | 21.5 | | 15.2 |
| weather.com | 9.6 | 23.8 | 3.0 | 13.7 |
| www.bbc.com/news | 47.3 | 25.7 | 33.5 | 14.0 |
| www.nytimes.com | 24.2 | 26.1 | 5.8 | 7.8 |
| www.pinterest.com | 32.3 | 28.0 | 18.0 | 16.6 |
| www.reddit.com/r/vita/ | 6.0 | 32.2 | 2.6 | not logged |
| www.cnn.com | 44.2 | 40.6 | 24.7 | 22.0 |
| www.ebay.com | 42.5 | 42.0 | 32.2 | 29.1 |
| www.npr.org | 43.2 | 49.5 | 26.9 | 28.6 |
| www.washingtonpost.com | 16.4 | over 60 | 8.7 | |
| www.theverge.com | over 60 | over 60 | | |
| loaded | 25 | 25 | | |
| median (s) | 14.4 | 16.4 | | |
| inside 20 s | 19 | 16 | | |

- Of the 24 sites that loaded in both, script took 191 s and 208 s before,
  layout 15 s and 12, styles 40 and 37, style sheets 29 and 28, drawing 10 and
  14. What the build changed is in none of them by more than the runs differ.
- The three that left the 20 s did more in this run: weather.com ran 13.7 s of
  script for 3.0, reddit.com came to its page of posts where it had stopped at
  a check, and The Washington Post did not finish. It did not freeze the
  browser, as it had with the JIT on.
- Wikipedia came first, on a build whose caches were empty: the prelude was
  read from its source, 1.4 s for 0.5, and every script was compiled.

## The site test on c45cf3d and 3003f90 (hardware, 2026-12-24)

The same list, JIT off, each run straight after its build was installed. The
seconds to load on the three builds of the day, and of script in the first and
the last:

| Site | da0c8d7 | c45cf3d | 3003f90 | script, da0c8d7 | script, 3003f90 |
|---|---|---|---|---|---|
| stackoverflow.com/questions | 1.3 | 1.3 | 1.3 | 0.0 | 0.0 |
| www.fandom.com | 2.8 | 1.9 | 2.0 | 0.2 | 0.3 |
| x.com | 2.7 | 3.0 | 2.5 | 0.1 | 0.2 |
| www.reddit.com/r/vita/ | 32.2 | 6.1 | 6.1 | not logged | 2.5 |
| old.reddit.com/r/vita/ | 8.9 | 4.8 | 6.3 | 2.8 | 2.1 |
| www.apple.com | 11.5 | 9.6 | 9.1 | 6.7 | 4.2 |
| www.espn.com | 9.7 | 8.3 | 9.2 | 2.5 | 2.0 |
| www.target.com | 12.5 | 10.9 | 10.2 | 2.1 | 1.9 |
| www.amazon.com | 12.9 | 12.0 | 10.6 | 6.9 | 4.9 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 16.4 | 10.3 | 12.0 | 0.9 | 1.0 |
| medium.com | 9.5 | 13.5 | 12.5 | 6.1 | 8.7 |
| www.youtube.com | 10.0 | 9.5 | 13.0 | 2.1 | 4.8 |
| github.com/vitasdk | 13.9 | 14.5 | 14.2 | 4.2 | 4.2 |
| www.yahoo.com | 16.7 | 16.0 | 14.7 | 6.1 | 5.4 |
| duckduckgo.com | 16.5 | 16.5 | 15.2 | 9.6 | 9.7 |
| open.spotify.com | 11.7 | 15.4 | 15.3 | 4.6 | 8.0 |
| www.bbc.com/news | 25.7 | 27.0 | 25.3 | 14.0 | 13.4 |
| www.washingtonpost.com | over 60 | 14.4 | 25.3 | | 8.0 |
| www.pinterest.com | 28.0 | 32.9 | 27.0 | 16.6 | 16.5 |
| www.nytimes.com | 26.1 | 26.3 | 27.6 | 7.8 | 8.4 |
| www.theguardian.com/international | 17.8 | 30.0 | 31.4 | 4.1 | 15.2 |
| www.ebay.com | 42.0 | 40.6 | 42.9 | 29.1 | 32.8 |
| www.cnn.com | 40.6 | over 60 | 44.0 | 22.0 | 24.8 |
| www.npr.org | 49.5 | 48.4 | 48.3 | 28.6 | 28.4 |
| www.twitch.tv | 21.5 | 45.7 | 50.7 | 15.2 | 28.0 |
| weather.com | 23.8 | 6.5 | 55.6 | 13.7 | 21.1 |
| www.theverge.com | over 60 | over 60 | over 60 | |  |
| loaded | 25 | 25 | 26 | | |
| median (s) | 16.4 | 14.4 | 14.7 | | |
| inside 20 s | 16 | 18 | 16 | | |

- Wikipedia's time on c45cf3d is of a load by itself: the browser was started
  again during the test, which counted that site as a crash. Nothing crashed.
- Three sites run far more script than on da0c8d7, since what had stopped it is
  fixed: the Guardian's adverts, and Twitch's check of the browser, go to their
  end. weather.com sent another page to each run; on 3003f90 its picture of
  608 by 380 behind the forecast took a quarter of a second at every redraw,
  most of the 6.2 s of drawing, to cut its corners through a transform.
- The Guardian's page is still built whole three times, 8 s: once for a script
  that reads a style before the page is laid out, once for a frame of an
  animation that came before the page could be, and once for more than 16
  children its adverts put into the body. The last two, and weather.com's
  corners, are changed after this run.
- eBay, NPR, CNN and Twitch spend 25 to 33 s in script. On eBay and NPR about
  14 s of it is the check that a person is there.

## The site test on d8bcf0c (hardware, 2026-12-24)

The same list, JIT off, straight after the build was installed:

| Site | 3003f90 | d8bcf0c | script, 3003f90 | script, d8bcf0c |
|---|---|---|---|---|
| stackoverflow.com/questions | 1.3 | 1.2 | 0.0 | 0.0 |
| www.fandom.com | 2.0 | 2.2 | 0.3 | 0.3 |
| x.com | 2.5 | 2.2 | 0.2 | 0.1 |
| old.reddit.com/r/vita/ | 6.3 | 5.7 | 2.0 | 2.1 |
| www.espn.com | 9.2 | 8.4 | 2.0 | 2.0 |
| www.apple.com | 9.1 | 9.1 | 4.2 | 4.2 |
| www.amazon.com | 10.6 | 10.2 | 4.9 | 4.5 |
| www.youtube.com | 13.0 | 10.3 | 4.8 | 2.4 |
| www.target.com | 10.2 | 11.1 | 1.9 | 1.8 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 12.0 | 11.7 | 0.9 | 0.9 |
| medium.com | 12.5 | 11.7 | 8.7 | 7.8 |
| open.spotify.com | 15.3 | 12.5 | 8.0 | 5.9 |
| www.theguardian.com/international | 31.4 | 13.7 | 15.2 | 3.8 |
| github.com/vitasdk | 14.2 | 14.4 | 4.2 | 4.2 |
| duckduckgo.com | 15.2 | 15.0 | 9.7 | 9.5 |
| www.twitch.tv | 50.7 | 16.0 | 28.0 | 10.7 |
| www.yahoo.com | 14.7 | 16.9 | 5.4 | 6.5 |
| weather.com | 55.6 | 23.7 | 21.1 | 13.6 |
| www.pinterest.com | 27.0 | 26.3 | 16.5 | 16.3 |
| www.theverge.com | over 60 | 26.4 | | 12.2 |
| www.nytimes.com | 27.6 | 29.1 | 8.4 | 7.7 |
| www.ebay.com | 42.9 | 38.3 | 32.8 | 28.5 |
| www.npr.org | 48.3 | 40.9 | 28.4 | 23.9 |
| www.bbc.com/news | 25.3 | 45.6 | 13.4 | 32.2 |
| www.reddit.com/r/vita/ | 6.1 | 52.8 | 2.5 | 24.5 |
| www.cnn.com | 44.0 | over 60 | 24.8 | |
| www.washingtonpost.com | 25.3 | over 60 | 8.0 | |
| loaded | 26 | 25 | | |
| median (s) | 14.7 | 13.7 | | |
| inside 20 s | 16 | 17 | | |

- The Verge finishes for the first time. The Guardian is not built again at
  all, where it was three times, and its adverts came without their long
  scripts in this run.
- weather.com's drawing is 1.5 s for 6.2: its picture's corners are cut only at
  their edges. Of the 24 sites that loaded in both, styles took 29 s for 38,
  layout 13 for 14, and drawing 11 for 16.
- BBC ran the same steps in the same time and then 15 s of advert scripts that
  had not come before. reddit.com came to its page of posts, where it had
  stopped at a check. CNN and The Washington Post did not finish, as each has
  not in one run of the last three.

## The JIT off and on, d8bcf0c (hardware, 2026-12-24)

The run above, JIT off, beside one of the same build and list with "Machine
code for scripts" on, from a fresh start:

| Site | JIT off | JIT on | script, off | script, on |
|---|---|---|---|---|
| stackoverflow.com/questions | 1.2 | 1.2 | 0.0 | 0.0 |
| www.fandom.com | 2.2 | 1.1 | 0.3 | 0.0 |
| x.com | 2.2 | 2.3 | 0.1 | 0.1 |
| old.reddit.com/r/vita/ | 5.7 | 8.6 | 2.1 | 3.9 |
| www.espn.com | 8.4 | 8.6 | 2.0 | 2.2 |
| www.apple.com | 9.1 | 8.9 | 4.2 | 4.4 |
| www.amazon.com | 10.2 | 13.2 | 4.5 | 7.3 |
| www.youtube.com | 10.3 | 10.6 | 2.4 | 1.9 |
| www.target.com | 11.1 | 12.3 | 1.8 | 2.0 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 11.7 | 11.0 | 0.9 | 0.9 |
| medium.com | 11.7 | 18.7 | 7.8 | 13.0 |
| open.spotify.com | 12.5 | 16.5 | 5.9 | 8.3 |
| www.theguardian.com/international | 13.7 | 14.7 | 3.8 | 5.1 |
| github.com/vitasdk | 14.4 | 14.4 | 4.2 | 4.3 |
| duckduckgo.com | 15.0 | 15.9 | 9.5 | 9.8 |
| www.twitch.tv | 16.0 | 57.3 | 10.7 | 29.6 |
| www.yahoo.com | 16.9 | 16.1 | 6.5 | 6.0 |
| weather.com | 23.7 | 6.0 | 13.6 | 2.3 |
| www.pinterest.com | 26.3 | 22.9 | 16.3 | 14.2 |
| www.theverge.com | 26.4 | over 60 | 12.2 |  |
| www.nytimes.com | 29.1 | 32.9 | 7.7 | 7.3 |
| www.ebay.com | 38.3 | 34.1 | 28.5 | 24.9 |
| www.npr.org | 40.9 | 41.0 | 23.9 | 23.4 |
| www.bbc.com/news | 45.6 | 47.1 | 32.2 | 33.3 |
| www.reddit.com/r/vita/ | 52.8 | 32.2 | 24.5 | 18.2 |
| www.cnn.com | over 60 | 54.1 |  | 25.5 |
| www.washingtonpost.com | over 60 | 14.4 |  | 6.7 |
| loaded | 25 | 26 | | |
| median (s) | 13.7 | 14.6 | | |
| inside 20 s | 17 | 18 | | |

- Over the 24 sites that loaded in both, script took 214 s with the JIT off and
  222 with it on. As in the first pair of runs, it does not make a load
  faster.
- The largest differences are what the site sent: Twitch ran
  its check for half a minute with the JIT on, as it did on `3003f90` with it
  off, and weather.com sent a page with a sixth of the script. Medium's script
  ran 5 s longer and Amazon's 3; one run each does not say whether that was the
  JIT or the page.
- The Verge finished only with the JIT off, CNN and The Washington Post only
  with it on. All three have missed the minute in earlier runs with it off.

## The site test on 8581789, JIT off and on (hardware, 2026-12-24)

The same list, each run from a fresh start, beside the run before with the JIT
off:

| Site | d8bcf0c, off | 8581789, off | 8581789, on | script, off | script, on |
|---|---|---|---|---|---|
| stackoverflow.com/questions | 1.2 | 1.3 | 1.3 | 0.0 | 0.0 |
| x.com | 2.2 | 2.5 | 2.3 | 0.3 | 0.1 |
| www.fandom.com | 2.2 | 2.6 | 2.2 | 0.3 | 0.3 |
| old.reddit.com/r/vita/ | 5.7 | 8.0 | 8.6 | 3.6 | 3.1 |
| www.youtube.com | 10.3 | 8.3 | 10.4 | 1.3 | 2.6 |
| www.apple.com | 9.1 | 8.7 | 8.8 | 4.7 | 4.6 |
| www.espn.com | 8.4 | 9.4 | 9.3 | 2.8 | 2.5 |
| www.amazon.com | 10.2 | 10.6 | 11.2 | 4.8 | 5.1 |
| en.m.wikipedia.org/wiki/PlayStation_Vita | 11.7 | 11.7 | 10.8 | 0.8 | 0.9 |
| www.target.com | 11.1 | 11.8 | 10.7 | 3.0 | 2.0 |
| medium.com | 11.7 | 12.5 | 12.5 | 8.5 | 8.6 |
| www.washingtonpost.com | over 60 | 14.2 | 14.5 | 7.0 | 7.5 |
| github.com/vitasdk | 14.4 | 14.7 | 15.0 | 4.2 | 4.3 |
| duckduckgo.com | 15.0 | 14.9 | 15.7 | 9.1 | 9.6 |
| www.twitch.tv | 16.0 | 15.4 | 52.7 | 10.8 | 29.6 |
| open.spotify.com | 12.5 | 16.5 | 11.2 | 10.2 | 4.4 |
| weather.com | 23.7 | 24.3 | 24.5 | 13.8 | 13.9 |
| www.theguardian.com/international | 13.7 | 26.1 | 29.9 | 12.0 | 12.8 |
| www.theverge.com | 26.4 | 26.9 | over 60 | 12.2 |  |
| www.pinterest.com | 26.3 | 27.4 | 27.1 | 17.0 | 16.6 |
| www.nytimes.com | 29.1 | 30.1 | 28.4 | 8.4 | 8.7 |
| www.ebay.com | 38.3 | 38.6 | 40.0 | 29.4 | 28.0 |
| www.bbc.com/news | 45.6 | 46.3 | 46.2 | 33.6 | 33.9 |
| www.npr.org | 40.9 | 50.6 | 36.5 | 29.9 | 21.4 |
| www.reddit.com/r/vita/ | 52.8 | 51.4 | 31.7 | 23.4 | 19.4 |
| www.cnn.com | over 60 | 55.0 | 53.8 | 27.2 | 26.6 |
| www.yahoo.com | 16.9 | 55.3 | 16.6 | 32.4 | 6.3 |
| loaded | 25 | 27 | 26 | | |
| median (s) | 13.7 | 14.9 | 15.0 | | |
| inside 20 s | 17 | 16 | 16 | | |

- Every site loaded in one run for the first time, with the JIT off; the
  median is higher for counting the two that had not.
- Yahoo ran 32 s of script where it had run 6, and The Guardian 12 where it had
  4: each is adverts that came in one run and not in another. Yahoo is back at
  16.6 s in the run after.
- Over the 26 sites that loaded in both runs of this build, script took 298 s
  with the JIT off and 273 with it on. Yahoo alone is 26 s of that, so a third
  pair says what the first two did: no gain that shows over what the sites
  send. Twitch ran its check for half a minute in one run of the two.

## YouTube's desktop watch page, d207df6 against 2520944

One load of each on the Vita, 27 December 2026, the same video, from the
address being opened. Single runs: a second or two either way is noise.

| | d207df6 | 2520944 |
|---|---:|---:|
| Load event (s) | 22.6 | 20.7 |
| Longest freeze (s) | 16.1 | 15.4 |
| Uncaught page errors | 0 | 0 |

The freeze is YouTube's framework setting up the page's components in one
task. The builds before d207df6 threw one uncaught error on this page.

The same video with 15a033a, on 27 December 2026, the prelude's bytecode on the
card this time where the two above compiled it (1.0 s): load event 18.9 s,
longest freeze 18.3 s, no uncaught error. Then two videos one after the other
with the same build and the cache on, the second from the cache:

| | first | second |
|---|---:|---:|
| Loaded (s) | 20.4 | 31.6 |
| Scripts compiled on the page's thread (s) | 5.3 | 13.9 |

The second compiled every script itself, as only fetched ones went to the
compile threads, and a third ran out of memory in the 9.5 MB one with the page
before it still held. With fcec1ff, one video after the other, the second again
from the cache:

| | first | second |
|---|---:|---:|
| Loaded (s) | 20.1 | 29.0 |
| Scripts compiled or read on the page's thread (s) | not read | 5.3 |

The second read its three large scripts compiled from the card: 3.4 MB in 1.0 s
(3.3 compiling), 1.2 MB in 0.4 (1.3) and 9.5 MB in 2.5 (7.1 to 10.7). The page
before it was let go of for them, 67 MB of the heap free becoming 130, and
nothing ran out of memory. One run each.

With e3a790f, whose idle callbacks have one wake-up at a time, one load of the
first video on 27 December 2026, its scripts from the card as in the second
column above: loaded in 27.2 s, longest freeze 17.5 s (18.5 with fcec1ff). After
the video stopped the main thread was busy 21% of the time, where it had been
66%. The video still stopped, at 0:29, some 160 s after the page opened.

The same with 998000c, the same day: loaded in 27.4 s, longest freeze 17.2 s, the
page built again 6 times where it had been 30, and no collection of 2.4 s for a
frame that closed where there had been three. 747 of 769 pictures were shown
(627 of 654). The video stopped at 0:26.

The same with 4f4ab49, the same day: loaded in 28.1 s, longest freeze 15.8 s, the
main thread busy 63% of the time the video played (78 with 998000c). The video
stopped at 0:23; see `notes/media.md` for what the server said.

With 1d7d742, the same day, the desktop page and then the mobile one (`app=m`),
one load each in one run of the browser, so the mobile page's connections and
some of its files were already there. "Token" is YouTube's proof-of-origin token,
from the address being opened:

| | desktop | mobile |
|---|---:|---:|
| Loaded (s) | 28.3 | 26.0 |
| Longest freeze (s) | 17.9 | 4.9 |
| Token made (s) | 124 | 48 |
| Pictures shown | 329 of 337 | 1854 of 1859 |
| Video stopped at | 0:22 at most | 1:02 |

With e39e79f, 28 December 2026, the phone page with "Ask for mobile sites" on, much
of it from the cache: loaded in 10.2 s, the token asked for after 32 s, 1626 of
1644 pictures shown, the video stopped at 1:02.

## The site test, build bd281e8 (hardware, 28 December 2026, first run)

Build `bd281e8`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **22 of 27** | **16.1 s** | **13** | **4** |

**Settings:** cache on, "Ask for mobile sites" on, JIT on, verbose log on. The run it is
set beside had the cache and the JIT off and asked for desktop sites, so some sites
sent a different page and the two are not like for like.

Seconds, fastest first. "Before" is build `8581789` on 24 December. Each block of a
bar is 4 seconds, so five blocks is the goal. The last five columns are where the
browser's own time went; they overlap and leave out waiting for the network.

| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |
|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| fandom.com | **1.4** | `█` | 2.6 | -1.2 | 0.0 | 0.2 | 0.0 | 0.0 | 0.1 |
| stackoverflow.com | **1.7** | `█` | 1.3 | +0.4 | 0.0 | 0.4 | 0.0 | 0.0 | 0.0 |
| x.com | **4.2** | `█` | 2.5 | +1.7 | 0.8 | 0.6 | 0.1 | 0.5 | 0.2 |
| espn.com | **10.7** | `███` | 9.4 | +1.3 | 3.3 | 0.5 | 0.5 | 1.7 | 0.3 |
| apple.com | **10.8** | `███` | 8.7 | +2.1 | 5.3 | 0.8 | 0.3 | 0.8 | 0.8 |
| wikipedia.org | **10.9** | `███` | 11.7 | -0.8 | 1.4 | 3.5 | 1.7 | 0.1 | 0.1 |
| youtube.com | **11.0** | `███` | 8.3 | +2.7 | 3.3 | 0.6 | 0.0 | 0.3 | 0.1 |
| weather.com | **11.0** | `███` | 24.3 | -13.3 | 5.6 | 0.5 | 0.2 | 0.6 | 0.6 |
| open.spotify.com | **14.8** | `████` | 16.5 | -1.7 | 7.0 | 0.4 | 0.1 | 0.2 | 0.1 |
| target.com | **15.1** | `████` | 11.8 | +3.3 | 4.5 | 1.3 | 0.4 | 0.5 | 0.5 |
| amazon.com | **15.5** | `████` | 10.6 | +4.9 | 9.9 | 1.9 | 0.4 | 0.8 | 1.2 |
| duckduckgo.com | **16.7** | `████` | 14.9 | +1.8 | 6.5 | 1.6 | 1.0 | 0.2 | 0.8 |
| github.com | **17.2** | `████` | 14.7 | +2.5 | 4.9 | 1.5 | 0.3 | 1.0 | 0.1 |
| yahoo.com | **23.3** | `██████` | 55.3 | -32.0 | 11.7 | 1.6 | 0.8 | 0.8 | 0.8 |
| ebay.com | **26.3** | `███████` | 38.6 | -12.3 | 14.5 | 1.8 | 1.6 | 0.6 | 1.1 |
| reddit.com | **29.6** | `███████` | 51.4 | -21.8 | 15.0 | 3.7 | 0.3 | 1.1 | 0.6 |
| pinterest.com | **33.8** | `████████` | 27.4 | +6.4 | 21.9 | 0.6 | 0.2 | 0.8 | 0.2 |
| theguardian.com | **37.0** | `█████████` | 26.1 | +10.9 | 16.7 | 2.9 | 2.4 | 0.7 | 0.6 |
| old.reddit.com | **37.1** | `█████████` | 8.0 | +29.1 | 11.9 | 1.1 | 0.1 | 1.1 | 0.5 |
| bbc.com | **37.1** | `█████████` | 46.3 | -9.2 | 22.3 | 0.8 | 1.2 | 0.3 | 0.3 |
| nytimes.com | **42.3** | `███████████` | 30.1 | +12.2 | 15.5 | 8.4 | 2.2 | 0.8 | 0.2 |
| npr.org | **50.7** | `█████████████` | 50.6 | +0.1 | 27.9 | 3.5 | 1.4 | 2.0 | 0.3 |
| cnn.com | over 60 | `███████████████` | 55.0 |  |  |  |  |  |  |
| theverge.com | over 60 | `███████████████` | 26.9 |  |  |  |  |  |  |
| washingtonpost.com | no answer | ` ` | 14.2 |  |  |  |  |  |  |
| medium.com | over 60 | `███████████████` | 12.5 |  |  |  |  |  |  |
| twitch.tv | over 60 | `███████████████` | 15.4 |  |  |  |  |  |  |

**What stands out**

- **Medium** ran one library's data store (Apollo) for 18 seconds without a break.
  Its site is a new version since the last run.
- **old.reddit.com** sends the login page of the new site now, with its scripts and
  its check that a person is there.
- **The Washington Post** could not be reached; its last time was 14.2 seconds.
- **Script** is the largest part of every site over 20 seconds.
- **weather.com, Yahoo and reddit.com** differ mostly by which adverts and checks
  they sent, as they have between earlier runs.
- With the cache on, each script over 16 KB seen for the first time cost about 0.1
  seconds of looking for files that were not there. Fixed after this run.

## The site test, build a1d68be (hardware, 28 December 2026, second run)

Build `a1d68be`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **26 of 27** | **19.1 s** | **13** | **1** |

Four more sites load than in the run before, all of them slow ones, which is why the
median is higher. Over the 22 sites that loaded both times it is where it was, 16.1
seconds then and 16.3 now: 17 of the 22 are faster, and three are much slower.

**Settings:** the same as the run it is set beside: cache on, "Ask for mobile sites" on,
JIT on, verbose log on.

Seconds, fastest first. "Before" is build `bd281e8`, the same day. Each block of a
bar is 4 seconds, so five blocks is the goal. The last five columns are where the
browser's own time went; they overlap and leave out waiting for the network.

| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |
|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| stackoverflow.com | **1.6** | `█` | 1.7 | -0.1 | 0.0 | 0.4 | 0.0 | 0.0 | 0.0 |
| fandom.com | **1.9** | `█` | 1.4 | +0.5 | 0.5 | 0.2 | 0.0 | 0.0 | 0.1 |
| x.com | **3.3** | `█` | 4.2 | -0.9 | 0.3 | 0.4 | 0.0 | 0.5 | 0.3 |
| espn.com | **8.1** | `██` | 10.7 | -2.6 | 2.5 | 0.4 | 0.4 | 1.6 | 0.4 |
| apple.com | **8.9** | `██` | 10.8 | -1.9 | 4.7 | 0.8 | 0.3 | 0.7 | 0.5 |
| youtube.com | **9.1** | `██` | 11.0 | -1.9 | 2.4 | 0.4 | 0.0 | 0.7 | 0.2 |
| wikipedia.org | **10.6** | `███` | 10.9 | -0.3 | 1.2 | 3.3 | 1.6 | 0.1 | 0.1 |
| target.com | **12.5** | `███` | 15.1 | -2.5 | 2.1 | 1.3 | 0.4 | 0.4 | 0.5 |
| amazon.com | **13.4** | `███` | 15.5 | -2.1 | 7.5 | 1.8 | 0.4 | 1.0 | 1.1 |
| github.com | **14.5** | `████` | 17.2 | -2.7 | 4.2 | 1.6 | 0.3 | 1.2 | 0.1 |
| duckduckgo.com | **15.2** | `████` | 16.7 | -1.5 | 9.3 | 1.6 | 1.0 | 0.2 | 0.8 |
| yahoo.com | **17.3** | `████` | 23.3 | -6.1 | 6.0 | 1.1 | 0.8 | 0.8 | 1.4 |
| open.spotify.com | **17.5** | `████` | 14.8 | +2.8 | 8.5 | 1.0 | 0.4 | 0.2 | 0.4 |
| old.reddit.com | **20.6** | `█████` | 37.1 | -16.5 | 8.0 | 1.1 | 0.2 | 1.2 | 0.5 |
| washingtonpost.com | **21.3** | `█████` | no answer |  | 9.0 | 1.2 | 0.4 | 0.3 | 0.5 |
| pinterest.com | **26.8** | `███████` | 33.8 | -7.0 | 17.0 | 0.6 | 0.2 | 0.8 | 0.2 |
| reddit.com | **26.9** | `███████` | 29.6 | -2.6 | 13.7 | 3.7 | 0.3 | 1.1 | 0.6 |
| theguardian.com | **30.0** | `███████` | 37.0 | -7.0 | 13.1 | 5.5 | 3.1 | 1.4 | 0.6 |
| nytimes.com | **31.5** | `████████` | 42.3 | -10.9 | 9.6 | 3.8 | 1.3 | 1.1 | 0.3 |
| theverge.com | **35.9** | `█████████` | over 60 |  | 18.9 | 1.3 | 0.6 | 0.3 | 1.5 |
| npr.org | **39.8** | `██████████` | 50.7 | -10.9 | 21.0 | 3.6 | 1.5 | 1.5 | 0.4 |
| medium.com | **46.1** | `████████████` | over 60 |  | 15.6 | 0.6 | 0.1 | 0.3 | 0.1 |
| ebay.com | **48.7** | `████████████` | 26.3 | +22.4 | 34.9 | 4.0 | 2.0 | 0.8 | 2.2 |
| bbc.com | **50.2** | `█████████████` | 37.1 | +13.1 | 36.1 | 0.8 | 1.3 | 0.5 | 0.3 |
| twitch.tv | **53.5** | `█████████████` | over 60 |  | 23.0 | 0.3 | 0.1 | 0.3 | 0.5 |
| weather.com | **59.1** | `███████████████` | 11.0 | +48.2 | 21.8 | 3.3 | 1.2 | 0.7 | 1.6 |
| cnn.com | over 60 | `███████████████` | over 60 |  |  |  |  |  |  |

**What stands out**

- **Compiled scripts** are no longer looked for on the memory card when they are not
  there: stops after a script arrived went from 21.7 to 4.5 seconds over the whole
  test, and the same look-up as each script ran is gone too.
- **The New York Times** spends 3.8 seconds on styles, from 8.4: a rule's variables
  are taken as one now.
- **weather.com, eBay and BBC** are slower. They sent more this time: weather.com
  4.2 MB of script over 122 requests, from 2.9 MB over 72; eBay 1.3 MB of script
  from 0.9; BBC 5.5 MB from 4.7. Whether that is all of it is not known.
- **Script** is the largest part of nearly every site over 20 seconds.

## The site test on f5856f8 (hardware, 2026-12-28)

Build `f5856f8`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **26 of 27** | **17.1 s** | **15** | **1** |

This run is no faster than the one of 24 December it is set beside. Of the 25 sites that
loaded in both, eight are more than half a second faster and fourteen slower: 506 seconds
in all, from 478, and a median of 15.5, from 14.5. Some of that is what the sites sent.
What of it is the browser is being looked for, site by site.

**Settings:** the cache was off and the JIT on in both. The cache stays off for these tests
from now on, so that every load timed is a first visit: every file fetched, every script
compiled. The verbose log was on in this run, and may not have been in the other.

Seconds, fastest first. "Before" is build `8581789` on 24 December, with the JIT on.
Each block of a bar is 4 seconds, so five blocks is the goal. The last five columns are
where the browser's own time went; they overlap and leave out waiting for the network.

| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |
|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| stackoverflow.com | **1.4** | `█` | 1.3 | +0.1 | 0.0 | 0.1 | 0.0 | 0.0 | 0.0 |
| fandom.com | **1.5** | `█` | 2.2 | -0.7 | 0.0 | 0.0 | 0.0 | 0.0 | 0.3 |
| x.com | **3.1** | `█` | 2.3 | +0.8 | 0.5 | 0.4 | 0.1 | 0.5 | 0.2 |
| espn.com | **7.2** | `██` | 9.3 | -2.1 | 2.5 | 0.5 | 0.3 | 1.6 | 0.3 |
| weather.com | **8.3** | `██` | 24.5 | -16.2 | 2.8 | 0.6 | 0.2 | 0.5 | 1.7 |
| youtube.com | **10.1** | `███` | 10.4 | -0.3 | 2.3 | 0.2 | 0.0 | 0.3 | 0.2 |
| wikipedia.org | **10.8** | `███` | 10.8 | +0.0 | 1.1 | 3.5 | 1.8 | 0.1 | 0.1 |
| apple.com | **10.9** | `███` | 8.8 | +2.1 | 7.5 | 0.9 | 0.3 | 0.7 | 0.3 |
| target.com | **11.5** | `███` | 10.7 | +0.8 | 1.7 | 0.8 | 0.4 | 0.5 | 0.5 |
| medium.com | **13.2** | `███` | 12.5 | +0.7 | 8.0 | 0.1 | 0.0 | 0.1 | 0.0 |
| github.com | **13.4** | `███` | 15.0 | -1.6 | 3.9 | 1.3 | 0.4 | 1.4 | 0.1 |
| amazon.com | **13.5** | `███` | 11.2 | +2.3 | 8.5 | 1.9 | 0.4 | 0.9 | 1.0 |
| open.spotify.com | **15.5** | `████` | 11.2 | +4.3 | 8.2 | 0.9 | 0.4 | 0.2 | 0.3 |
| yahoo.com | **18.6** | `█████` | 16.6 | +2.0 | 6.1 | 0.9 | 0.8 | 1.1 | 1.2 |
| washingtonpost.com | **19.9** | `█████` | 14.5 | +5.4 | 8.7 | 0.7 | 0.4 | 0.4 | 1.5 |
| duckduckgo.com | **21.5** | `█████` | 15.7 | +5.8 | 9.8 | 4.3 | 1.9 | 0.2 | 0.9 |
| old.reddit.com | **23.6** | `██████` | 8.6 | +15.0 | 11.3 | 1.0 | 0.2 | 1.1 | 0.8 |
| nytimes.com | **24.8** | `██████` | 28.4 | -3.6 | 11.5 | 4.0 | 1.3 | 0.8 | 0.3 |
| pinterest.com | **26.4** | `███████` | 27.1 | -0.7 | 16.4 | 0.6 | 0.2 | 0.9 | 0.2 |
| reddit.com | **27.8** | `███████` | 31.7 | -3.9 | 13.4 | 3.4 | 0.4 | 1.3 | 0.6 |
| theguardian.com | **31.8** | `████████` | 29.9 | +1.9 | 11.7 | 7.4 | 3.2 | 1.4 | 1.2 |
| theverge.com | **35.8** | `█████████` | over 60 |  | 21.4 | 1.0 | 0.6 | 0.4 | 2.1 |
| ebay.com | **38.8** | `██████████` | 40.0 | -1.2 | 26.0 | 2.7 | 1.3 | 0.7 | 1.9 |
| npr.org | **44.9** | `███████████` | 36.5 | +8.4 | 23.1 | 3.9 | 1.4 | 1.9 | 0.2 |
| bbc.com | **49.5** | `████████████` | 46.2 | +3.3 | 35.1 | 0.7 | 1.4 | 0.5 | 0.4 |
| twitch.tv | **57.8** | `██████████████` | 52.7 | +5.1 | 23.6 | 0.3 | 0.1 | 0.2 | 0.4 |
| cnn.com | over 60 | `███████████████` | 53.8 |  |  |  |  |  |  |

**What stands out**

- **CNN** read its style sheets in 3.7 seconds, from 8.7 in run 19, for the same 43,000 rules: each
  is put in its place without passing the others. It still does not finish: one job of
  its own script, working through economy figures, ran 28 seconds before it was stopped.
- **eBay** is ten seconds faster than in run 19. Its page is built again once for changes, from three
  times: a hidden icon no longer does it, and 1,917 changes went in in 0.27 seconds. The
  tracking script that read text over and over is no longer among what took longest.
- **weather.com and Medium** sent much less script this time (weather.com ran 2.8
  seconds of it, from 21.8 in run 19). That is the sites, not the browser.
- **DuckDuckGo** paid for the page before it: the Wikipedia article just left was still
  being styled and built, some 5 seconds of work that nobody would see, on the one thread
  the search needed. A page being left now waits (after this build).
- **old.reddit, NPR, The Washington Post, Twitch and Spotify** are 4 to 15 seconds slower
  than on 24 December. old.reddit, which now goes to a sign-in page, ran 11.3 seconds of
  script, from 3.1: 3.0 of them set up the frames and workers it makes, and 1.8 went
  through all the page's style rules again for each component it added. The second is put
  right after this build. The others are not explained yet.
- **Script** is still the largest part of nearly every site over 20 seconds.

## The site test on 22bb8aa (hardware, 2026-12-28)

Build `22bb8aa`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **26 of 27** | **16.2 s** | **14** | **1** |

Of the 26 sites that loaded in both runs, 14 are more than half a second faster than in
the run before and eight are slower. In all they took longer, 594 seconds from 542:
weather.com, Medium and The Verge took 86 more between them, and the rest 34 less.

**Settings:** the cache off, as it is for every speed test since, and the JIT and the verbose
log on, in both runs.

Seconds, fastest first. "Before" is build `f5856f8`, the same day. Each block of a bar is
4 seconds, so five blocks is the goal. The last five columns are where the browser's own
time went; they overlap and leave out waiting for the network.

| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |
|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| stackoverflow.com | **1.4** | `█` | 1.4 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 |
| fandom.com | **2.1** | `█` | 1.5 | +0.6 | 0.3 | 0.2 | 0.0 | 0.0 | 0.4 |
| x.com | **2.1** | `█` | 3.1 | -1.0 | 0.2 | 0.2 | 0.0 | 0.5 | 0.1 |
| espn.com | **6.8** | `██` | 7.2 | -0.4 | 2.1 | 0.5 | 0.2 | 1.4 | 0.2 |
| youtube.com | **9.4** | `██` | 10.1 | -0.7 | 2.9 | 0.3 | 0.1 | 0.3 | 0.2 |
| apple.com | **10.1** | `███` | 10.9 | -0.8 | 7.5 | 0.9 | 0.3 | 0.5 | 0.4 |
| target.com | **10.4** | `███` | 11.5 | -1.1 | 1.6 | 0.9 | 0.4 | 0.6 | 0.4 |
| wikipedia.org | **10.8** | `███` | 10.8 | 0.0 | 1.1 | 3.5 | 1.7 | 0.1 | 0.1 |
| amazon.com | **13.9** | `███` | 13.5 | +0.4 | 8.6 | 2.1 | 0.4 | 0.9 | 1.2 |
| github.com | **14.0** | `████` | 13.4 | +0.6 | 4.2 | 1.5 | 0.3 | 1.3 | 0.1 |
| duckduckgo.com | **15.2** | `████` | 21.5 | -6.3 | 9.1 | 1.7 | 0.7 | 0.2 | 1.0 |
| washingtonpost.com | **15.8** | `████` | 19.9 | -4.1 | 7.8 | 0.5 | 0.3 | 0.3 | 0.4 |
| open.spotify.com | **16.1** | `████` | 15.5 | +0.6 | 8.7 | 0.9 | 0.4 | 0.2 | 0.3 |
| yahoo.com | **16.3** | `████` | 18.6 | -2.3 | 6.5 | 1.6 | 0.8 | 0.8 | 0.7 |
| nytimes.com | **23.6** | `██████` | 24.8 | -1.2 | 9.7 | 4.5 | 1.3 | 0.9 | 0.3 |
| pinterest.com | **23.9** | `██████` | 26.4 | -2.5 | 15.3 | 0.6 | 0.2 | 0.8 | 0.1 |
| reddit.com | **27.1** | `███████` | 27.8 | -0.7 | 13.7 | 4.0 | 0.3 | 1.2 | 0.6 |
| theguardian.com | **28.8** | `███████` | 31.8 | -3.0 | 12.0 | 5.6 | 3.1 | 1.4 | 0.6 |
| old.reddit.com | **29.4** | `███████` | 23.6 | +5.8 | 8.7 | 0.9 | 0.2 | 1.0 | 0.5 |
| bbc.com | **34.5** | `█████████` | 49.5 | -15.0 | 22.3 | 0.8 | 1.3 | 0.4 | 0.4 |
| medium.com | **36.8** | `█████████` | 13.2 | +23.6 | 10.4 | 0.1 | 0.1 | 0.1 | 0.1 |
| ebay.com | **43.6** | `███████████` | 38.8 | +4.8 | 29.6 | 2.6 | 1.8 | 0.8 | 2.1 |
| npr.org | **44.1** | `███████████` | 44.9 | -0.8 | 22.2 | 2.6 | 1.3 | 2.1 | 0.2 |
| twitch.tv | **50.6** | `█████████████` | 57.8 | -7.2 | 21.5 | 0.1 | 0.1 | 0.1 | 0.3 |
| weather.com | **51.7** | `█████████████` | 8.3 | +43.4 | 16.1 | 1.0 | 0.8 | 0.8 | 3.8 |
| theverge.com | **55.1** | `██████████████` | 35.8 | +19.3 | 33.0 | 1.8 | 0.8 | 0.6 | 3.4 |
| cnn.com | over 60 | `███████████████` | over 60 |  |  |  |  |  |  |

**What stands out**

- **DuckDuckGo** is 6 seconds faster: the Wikipedia article before it is no longer styled
  and built behind it.
- **old.reddit's** sign-in page went through its style rules 26 times in 0.2 seconds, from
  82 times in 1.8. It loaded later all the same; its script took 2.6 seconds less, so what
  it waited for was not the browser's own work.
- **Medium** took 18 seconds in one stretch to put an answer from its server into Apollo,
  a library that keeps a site's data. In the run before, the answer came once the load had
  been counted as done, and the test went on to the next site partway through.
- **weather.com and The Verge** swing with the advertisements they send: weather.com took
  59, 8 and 52 seconds in three runs of one day.
- **NPR** runs a check for bots for 9 seconds. It hashes its own half a million characters
  with a dozen function calls for each.
- **BBC** is 15 seconds faster and ran 13 seconds less script. Nothing in this build
  explains that much, so it is likely what the site sent.
- **Script** is still the largest part of nearly every site over 20 seconds.
