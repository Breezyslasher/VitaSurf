# Benchmarks

How long pages take on a real PS Vita, over home Wi-Fi. The goal is every page
loaded and usable in under 20 seconds. Each older run, with what was learnt from
it, is in [benchmarks-history.md](benchmarks-history.md).

- [Latest run](#latest-run-28-december-2026-third-run)
- [Over time](#over-time)
- [Site by site](#site-by-site)
- [YouTube video](#youtube-video)
- [Against Sony's browser](#against-sonys-browser)
- [How it is measured](#how-it-is-measured)

## Latest run: 28 December 2026, third run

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

## Over time

The same test, build after build, with the same 27 sites. Blue is the median load, in
seconds; the red line is the 20 second goal.

```mermaid
%%{init: {"themeVariables": {"xyChart": {"plotColorPalette": "#4c8bf5, #e5534b"}}}}%%
xychart-beta
    title "Median load time, run by run"
    x-axis ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20"]
    y-axis "Seconds" 0 --> 25
    bar [23.5, 20.4, 12.7, 12.9, 14.4, 14.2, 12.9, 14.7, 13.9, 14.9, 13.9, 14.4, 16.4, 13.5, 14.4, 13.7, 14.9, 16.1, 19.1, 17.1]
    line [20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20]
```

| Run | Build | Date (2026) | Loaded, of 27 | Median (s) | Within 20 s |
|---:|:---|:---|---:|---:|---:|
| **20** | **f5856f8** | **28 Dec** | **26** | **17.1** | **15** |
| 19 | a1d68be | 28 Dec | 26 | 19.1 | 13 |
| 18 | bd281e8 | 28 Dec | 22 | 16.1 | 13 |
| 17 | 8581789 | 24 Dec | 27 | 14.9 | 16 |
| 16 | d8bcf0c | 24 Dec | 25 | 13.7 | 17 |
| 15 | 3003f90 | 24 Dec | 26 | 14.4 | 16 |
| 14 | c45cf3d | 24 Dec | 25 | 13.5 | 18 |
| 13 | da0c8d7 | 24 Dec | 25 | 16.4 | 16 |
| 12 | claude17 | 24 Dec | 25 | 14.4 | 19 |
| 11 | 1145 | 23 Dec | 26 | 13.9 | 18 |
| 10 | 1140 | 23 Dec | 24 | 14.9 | 16 |
| 9 | 1137 | 23 Dec | 25 | 13.9 | 17 |
| 8 | 1134 | 23 Dec | 23 | 14.7 | 16 |
| 7 | 1132 | 23 Dec | 24 | 12.9 | 17 |
| 6 | 1115 | 23 Dec | 25 | 14.2 | 15 |
| 5 | 1114 | 23 Dec | 20 | 14.4 | 16 |
| 4 | 1113 | 23 Dec | 22 | 12.9 | 17 |
| 3 | 1107 | 23 Dec | 22 | 12.7 | 16 |
| 2 | 921 | 15 Dec | 22 | 20.4 | 11 |
| 1 | 762 | 17 Oct | 19 | 23.5 | 6 |

One run says little about one site: what a site sends, and in what order, changes
from run to run. Runs 18 and 19 had the cache and the JIT on, 20 the JIT alone and the
rest neither; two builds were run a second time with the JIT on, which made no page
faster beyond what runs differ by (see the history). The medians are of the sites that loaded.

## Site by site

"Usual" is the median of nine runs up to 24 December, counting a site that did not
finish as over 60 seconds. "Finished" counts every run the site was in.

| Site | Latest (s) | Usual (s) | Best (s) | Finished |
|:---|---:|---:|---:|---:|
| stackoverflow.com | 1.4 | 1.3 | 1.2 | 24 of 24 |
| fandom.com | 1.5 | 2.0 | 1.0 | 23 of 23 |
| x.com | 3.1 | 2.5 | 1.8 | 23 of 23 |
| old.reddit.com | 23.6 | 7.9 | 4.5 | 24 of 24 |
| espn.com | 7.2 | 9.2 | 7.2 | 24 of 24 |
| apple.com | 10.9 | 10.6 | 8.7 | 23 of 24 |
| target.com | 11.5 | 10.8 | 9.7 | 23 of 23 |
| wikipedia.org | 10.8 | 10.9 | 9.8 | 24 of 24 |
| youtube.com | 10.1 | 11.2 | 6.2 | 24 of 24 |
| amazon.com | 13.5 | 11.3 | 10.0 | 24 of 24 |
| medium.com | 13.2 | 12.5 | 9.5 | 21 of 23 |
| open.spotify.com | 15.5 | 12.5 | 10.7 | 23 of 23 |
| github.com | 13.4 | 14.7 | 12.9 | 24 of 24 |
| duckduckgo.com | 21.5 | 15.2 | 12.3 | 24 of 24 |
| yahoo.com | 18.6 | 15.4 | 12.3 | 17 of 23 |
| washingtonpost.com | 19.9 | 16.4 | 13.8 | 17 of 23 |
| reddit.com | 27.8 | 18.9 | 5.7 | 22 of 24 |
| weather.com | 8.3 | 23.8 | 6.0 | 20 of 23 |
| pinterest.com | 26.4 | 27.4 | 22.5 | 22 of 23 |
| nytimes.com | 24.8 | 27.6 | 21.6 | 22 of 24 |
| theguardian.com | 31.8 | 28.6 | 13.7 | 24 of 24 |
| ebay.com | 38.8 | 40.6 | 24.8 | 20 of 24 |
| cnn.com | over 60 | 44.0 | 34.8 | 17 of 24 |
| bbc.com | 49.5 | 45.6 | 25.3 | 19 of 24 |
| npr.org | 44.9 | 48.3 | 34.3 | 19 of 24 |
| twitch.tv | 57.8 | 50.7 | 15.4 | 15 of 23 |
| theverge.com | 35.8 | over 60 | 25.0 | 5 of 23 |

fandom.com, stackoverflow.com and x.com send this browser a check or a cut-down page,
not the site itself, so their times say little.

## YouTube video

One video opened by its address. The video stops after about a minute because
YouTube's server stops sending it: it answers that it does not accept the page's
proof that a person is watching. [notes/media.md](notes/media.md) has what was tried.

| Build | Page | Loaded (s) | Longest freeze (s) | Video stopped at |
|:---|:---|---:|---:|---:|
| **7ddb84f** | phone | not read | not read | 1:01 |
| e39e79f | phone | 10.2 | not read | 1:02 |
| 1d7d742 | mobile | 26.0 | 4.9 | 1:02 |
| 1d7d742 | desktop | 28.3 | 17.9 | 0:22 at most |
| 4f4ab49 | desktop | 28.1 | 15.8 | 0:23 |
| 998000c | desktop | 27.4 | 17.2 | 0:26 |
| e3a790f | desktop | 27.2 | 17.5 | 0:29 |
| 15a033a | desktop | 18.9 | 18.3 | not read |
| 2520944 | desktop | 20.7 | 15.4 | not read |
| d207df6 | desktop | 22.6 | 16.1 | not read |

## Against Sony's browser

| Page | Sony's browser (s) | VitaSurf then (s) | VitaSurf now (s) |
|:---|---:|---:|---:|
| Wikipedia, "PlayStation Vita" | 13 | 27 (build 101) | **10.9** |

Sony's and the first VitaSurf time were taken by hand, from entering the address to the
page being readable. The last is the site test's, which waits for the whole load.

## How it is measured

**The site test** is in the Start menu, and is run with the cache switched off. It loads each address in
`ux0:data/VitaSurf/sitetest.txt` in turn, gives each 60 seconds and watches it for 8
more, and writes a `sitetest:` line for each to `log.txt`. A load ends when nothing is
being fetched any more. This makes the tables of the latest run from that log:

```
scripts/sitetest-table.py log.txt earlier-log.txt
```

**Every page** also logs its own load and where the time went:

```
page: <url> loaded in N ms
page: of that, html parse N ms, css N ms, images N ms, boxes and styles N ms, layout N ms
qjs: load event, runtime memory N KB; N scripts of N KB compiled in N ms, ran in N ms
```

What the total has over the sum of those is waiting for the network.
