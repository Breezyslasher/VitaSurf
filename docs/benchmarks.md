# Benchmarks

How long pages take on a real PS Vita, over home Wi-Fi. The goal is every page
loaded and usable in under 20 seconds. Each older run, with what was learnt from
it, is in [benchmarks-history.md](benchmarks-history.md).

- [Latest run](#latest-run-29-december-2026)
- [Over time](#over-time)
- [Site by site](#site-by-site)
- [YouTube video](#youtube-video)
- [Against Sony's browser](#against-sonys-browser)
- [How it is measured](#how-it-is-measured)

## Latest run: 29 December 2026

Build `71bd5d4`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **25 of 27** | **17.0 s** | **14** | **2** |

**This run is not a like-for-like comparison with the one before.** "Ask for mobile sites"
is off in this one, where sites are told what VitaSurf is. By the pages they got, it was on
in runs 18 to 21, which has sites take it for Chrome on an Android phone. YouTube and Twitch
sent their full sites in place of their mobile ones, and others may have chosen differently
too.

Of the 25 sites that loaded in both runs, 10 are at least half a second faster and 11
slower: 540 seconds in all, from 566. Reddit, which loaded in the run before, did not finish.

**Settings:** the cache and "Ask for mobile sites" off, the JIT and the verbose log on. A
YouTube video had been opened first, five minutes earlier; the runs before began with the
browser just started.

Seconds, fastest first. "Before" is build `22bb8aa`, the day before. Each block of a bar is
4 seconds, so five blocks is the goal. The last five columns are where the browser's own
time went; they overlap and leave out waiting for the network.

| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |
|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| fandom.com | **1.4** | `█` | 2.1 | -0.7 | 0.0 | 0.0 | 0.0 | 0.0 | 0.2 |
| stackoverflow.com | **1.5** | `█` | 1.4 | +0.1 | 0.0 | 0.1 | 0.0 | 0.0 | 0.0 |
| x.com | **2.2** | `█` | 2.1 | +0.1 | 0.1 | 0.2 | 0.0 | 0.5 | 0.3 |
| weather.com | **8.1** | `██` | 51.7 | -43.6 | 2.5 | 0.5 | 0.4 | 0.8 | 1.8 |
| wikipedia.org | **11.1** | `███` | 10.8 | +0.3 | 1.2 | 3.8 | 1.7 | 0.1 | 0.3 |
| apple.com | **11.4** | `███` | 10.1 | +1.3 | 7.5 | 2.2 | 0.6 | 0.6 | 0.5 |
| amazon.com | **11.7** | `███` | 13.9 | -2.2 | 7.7 | 1.8 | 0.4 | 0.8 | 0.8 |
| espn.com | **13.2** | `███` | 6.8 | +6.4 | 5.4 | 0.5 | 0.3 | 1.8 | 0.4 |
| github.com | **13.5** | `███` | 14.0 | -0.5 | 3.9 | 1.3 | 0.3 | 1.3 | 0.2 |
| duckduckgo.com | **13.9** | `███` | 15.2 | -1.3 | 8.2 | 1.7 | 0.6 | 0.2 | 0.3 |
| youtube.com | **14.9** | `████` | 9.4 | +5.5 | 1.5 | 0.3 | 0.3 | 1.6 | 0.2 |
| open.spotify.com | **15.4** | `████` | 16.1 | -0.7 | 8.0 | 1.0 | 0.4 | 0.2 | 0.3 |
| yahoo.com | **17.0** | `████` | 16.3 | +0.7 | 5.7 | 1.0 | 0.7 | 0.9 | 0.8 |
| washingtonpost.com | **17.8** | `████` | 15.8 | +2.0 | 9.2 | 1.4 | 0.7 | 0.2 | 0.2 |
| twitch.tv | **25.1** | `██████` | 50.6 | -25.5 | 12.0 | 0.2 | 0.0 | 0.3 | 0.1 |
| target.com | **26.1** | `███████` | 10.4 | +15.7 | 18.1 | 0.9 | 0.3 | 0.7 | 0.3 |
| pinterest.com | **28.5** | `███████` | 23.9 | +4.6 | 19.4 | 0.3 | 0.1 | 0.7 | 0.1 |
| nytimes.com | **28.9** | `███████` | 23.6 | +5.3 | 12.9 | 5.0 | 1.7 | 0.7 | 0.2 |
| ebay.com | **31.7** | `████████` | 43.6 | -11.9 | 22.6 | 2.1 | 1.0 | 0.9 | 0.8 |
| bbc.com | **32.6** | `████████` | 34.5 | -1.9 | 12.1 | 0.8 | 1.4 | 0.6 | 0.5 |
| theguardian.com | **34.7** | `█████████` | 28.8 | +5.9 | 13.8 | 3.4 | 3.7 | 0.7 | 0.8 |
| npr.org | **38.4** | `██████████` | 44.1 | -5.7 | 18.3 | 1.8 | 1.1 | 2.0 | 1.6 |
| medium.com | **38.7** | `██████████` | 36.8 | +1.9 | 10.5 | 0.3 | 0.1 | 0.1 | 0.1 |
| old.reddit.com | **48.4** | `████████████` | 29.4 | +19.0 | 14.6 | 1.0 | 0.1 | 1.1 | 1.4 |
| theverge.com | **53.8** | `█████████████` | 55.1 | -1.3 | 32.2 | 2.6 | 1.8 | 0.6 | 1.7 |
| reddit.com | over 60 | `███████████████` | 27.1 |  |  |  |  |  |  |
| cnn.com | over 60 | `███████████████` | over 60 |  |  |  |  |  |  |

**What stands out**

- **YouTube** sent 13 MB in place of 1, so it took 5.5 seconds longer, with half the script.
- **Twitch's** full site loads in half the time of its mobile one.
- **Target** ran 18 seconds of script, from 1.6. 82% of it was one file, `ssx.mod.js`, which
  looks at the browser it runs in. It was sent in the run before as well, and did little then.
- **Reddit and old.reddit** spent over 70% of their script in Google's reCAPTCHA and in code
  made from text, most likely its own. Reddit's page hardly ran either in the run before.
- **weather.com** took 8 seconds, from 52. It swings with the advertisements it is sent, as
  in the runs of the day before.
- **eBay** is 12 seconds faster and NPR 6, each with less script. One run does not say
  whether that is this build or what they sent.
- **CNN** still does not finish: its script held the browser for 24 seconds in one stretch.
- What this build made cheaper (attributes, where elements are, saving a site's data) cannot
  be seen in these times. It is measured on its own in [notes/dom.md](notes/dom.md).

## Over time

The same test, build after build, with the same 27 sites. Blue is the median load, in
seconds; the red line is the 20 second goal.

```mermaid
%%{init: {"themeVariables": {"xyChart": {"plotColorPalette": "#4c8bf5, #e5534b"}}}}%%
xychart-beta
    title "Median load time, run by run"
    x-axis ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22"]
    y-axis "Seconds" 0 --> 25
    bar [23.5, 20.4, 12.7, 12.9, 14.4, 14.2, 12.9, 14.7, 13.9, 14.9, 13.9, 14.4, 16.4, 13.5, 14.4, 13.7, 14.9, 16.1, 19.1, 17.1, 16.2, 17.0]
    line [20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20]
```

| Run | Build | Date (2026) | Loaded, of 27 | Median (s) | Within 20 s |
|---:|:---|:---|---:|---:|---:|
| **22** | **71bd5d4** | **29 Dec** | **25** | **17.0** | **14** |
| 21 | 22bb8aa | 28 Dec | 26 | 16.2 | 14 |
| 20 | f5856f8 | 28 Dec | 26 | 17.1 | 15 |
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
from run to run. Runs 18 and 19 had the cache and the JIT on, 20 to 22 the JIT alone
and the rest neither; 18 to 21 asked for mobile sites and 22 did not; two builds were run a second time with the JIT on, which made no page
faster beyond what runs differ by (see the history). The medians are of the sites that loaded.

## Site by site

"Usual" is the median of nine runs up to 24 December, counting a site that did not
finish as over 60 seconds. "Finished" counts every run the site was in.

| Site | Latest (s) | Usual (s) | Best (s) | Finished |
|:---|---:|---:|---:|---:|
| stackoverflow.com | 1.5 | 1.3 | 1.2 | 26 of 26 |
| fandom.com | 1.4 | 2.0 | 1.0 | 25 of 25 |
| x.com | 2.2 | 2.5 | 1.8 | 25 of 25 |
| old.reddit.com | 48.4 | 7.9 | 4.5 | 26 of 26 |
| espn.com | 13.2 | 9.2 | 6.8 | 26 of 26 |
| apple.com | 11.4 | 10.6 | 8.7 | 25 of 26 |
| target.com | 26.1 | 10.8 | 9.7 | 25 of 25 |
| wikipedia.org | 11.1 | 10.9 | 9.8 | 26 of 26 |
| youtube.com | 14.9 | 11.2 | 6.2 | 26 of 26 |
| amazon.com | 11.7 | 11.3 | 10.0 | 26 of 26 |
| medium.com | 38.7 | 12.5 | 9.5 | 23 of 25 |
| open.spotify.com | 15.4 | 12.5 | 10.7 | 25 of 25 |
| github.com | 13.5 | 14.7 | 12.9 | 26 of 26 |
| duckduckgo.com | 13.9 | 15.2 | 12.3 | 26 of 26 |
| yahoo.com | 17.0 | 15.4 | 12.3 | 19 of 25 |
| washingtonpost.com | 17.8 | 16.4 | 13.8 | 19 of 25 |
| reddit.com | over 60 | 18.9 | 5.7 | 23 of 26 |
| weather.com | 8.1 | 23.8 | 6.0 | 22 of 25 |
| pinterest.com | 28.5 | 27.4 | 22.5 | 24 of 25 |
| nytimes.com | 28.9 | 27.6 | 21.6 | 24 of 26 |
| theguardian.com | 34.7 | 28.6 | 13.7 | 26 of 26 |
| ebay.com | 31.7 | 40.6 | 24.8 | 22 of 26 |
| cnn.com | over 60 | 44.0 | 34.8 | 17 of 26 |
| bbc.com | 32.6 | 45.6 | 25.3 | 21 of 26 |
| npr.org | 38.4 | 48.3 | 34.3 | 21 of 26 |
| twitch.tv | 25.1 | 50.7 | 15.4 | 17 of 25 |
| theverge.com | 53.8 | over 60 | 25.0 | 7 of 25 |

fandom.com, stackoverflow.com and x.com send this browser a check or a cut-down page,
not the site itself, so their times say little.

## YouTube video

One video opened by its address. The video stops after about a minute because
YouTube's server stops sending it: it answers that it does not accept the page's
proof that a person is watching. [notes/media.md](notes/media.md) has what was tried.

| Build | Page | Loaded (s) | Longest freeze (s) | Video stopped at |
|:---|:---|---:|---:|---:|
| **71bd5d4** | desktop | 33.1 | 17.5 | never began |
| 7b4bd7f | desktop | 44.9 | 17.5 | never began |
| 7ddb84f | phone | not read | not read | 1:01 |
| e39e79f | phone | 10.2 | not read | 1:02 |
| 1d7d742 | mobile | 26.0 | 4.9 | 1:02 |
| 1d7d742 | desktop | 28.3 | 17.9 | 0:22 at most |
| 4f4ab49 | desktop | 28.1 | 15.8 | 0:23 |
| 998000c | desktop | 27.4 | 17.2 | 0:26 |
| e3a790f | desktop | 27.2 | 17.5 | 0:29 |
| 15a033a | desktop | 18.9 | 18.3 | not read |
| 2520944 | desktop | 20.7 | 15.4 | not read |
| d207df6 | desktop | 22.6 | 16.1 | not read |

The load on 7b4bd7f was read from while it went on, which slows it, so the two times at the
top do not say that 71bd5d4 is faster. In both, the video was ready some 40 seconds in and
stood at 0:00 until the player gave up.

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
