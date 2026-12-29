# Benchmarks

How long pages take on a real PS Vita, over home Wi-Fi. The goal is every page
loaded and usable in under 20 seconds. Each older run, with what was learnt from
it, is in [benchmarks-history.md](benchmarks-history.md).

- [Latest run](#latest-run-28-december-2026-fourth-run)
- [Over time](#over-time)
- [Site by site](#site-by-site)
- [YouTube video](#youtube-video)
- [Against Sony's browser](#against-sonys-browser)
- [How it is measured](#how-it-is-measured)

## Latest run: 28 December 2026, fourth run

Build `22bb8aa`, 27 sites one after the other, 60 seconds each at most.

| Loaded | Median | Within 20 s | Did not finish in 60 s |
|:---:|:---:|:---:|:---:|
| **26 of 27** | **16.2 s** | **14** | **1** |

Of the 26 sites that loaded in both runs, 14 are more than half a second faster than in
the run before and eight are slower. In all they took longer, 594 seconds from 542:
weather.com, Medium and The Verge took 86 more between them, and the rest 34 less.

**Settings:** the cache off, as it is for every speed test now, and the JIT and the verbose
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

## Over time

The same test, build after build, with the same 27 sites. Blue is the median load, in
seconds; the red line is the 20 second goal.

```mermaid
%%{init: {"themeVariables": {"xyChart": {"plotColorPalette": "#4c8bf5, #e5534b"}}}}%%
xychart-beta
    title "Median load time, run by run"
    x-axis ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21"]
    y-axis "Seconds" 0 --> 25
    bar [23.5, 20.4, 12.7, 12.9, 14.4, 14.2, 12.9, 14.7, 13.9, 14.9, 13.9, 14.4, 16.4, 13.5, 14.4, 13.7, 14.9, 16.1, 19.1, 17.1, 16.2]
    line [20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20]
```

| Run | Build | Date (2026) | Loaded, of 27 | Median (s) | Within 20 s |
|---:|:---|:---|---:|---:|---:|
| **21** | **22bb8aa** | **28 Dec** | **26** | **16.2** | **14** |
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
from run to run. Runs 18 and 19 had the cache and the JIT on, 20 and 21 the JIT alone
and the rest neither; two builds were run a second time with the JIT on, which made no page
faster beyond what runs differ by (see the history). The medians are of the sites that loaded.

## Site by site

"Usual" is the median of nine runs up to 24 December, counting a site that did not
finish as over 60 seconds. "Finished" counts every run the site was in.

| Site | Latest (s) | Usual (s) | Best (s) | Finished |
|:---|---:|---:|---:|---:|
| stackoverflow.com | 1.4 | 1.3 | 1.2 | 25 of 25 |
| fandom.com | 2.1 | 2.0 | 1.0 | 24 of 24 |
| x.com | 2.1 | 2.5 | 1.8 | 24 of 24 |
| old.reddit.com | 29.4 | 7.9 | 4.5 | 25 of 25 |
| espn.com | 6.8 | 9.2 | 6.8 | 25 of 25 |
| apple.com | 10.1 | 10.6 | 8.7 | 24 of 25 |
| target.com | 10.4 | 10.8 | 9.7 | 24 of 24 |
| wikipedia.org | 10.8 | 10.9 | 9.8 | 25 of 25 |
| youtube.com | 9.4 | 11.2 | 6.2 | 25 of 25 |
| amazon.com | 13.9 | 11.3 | 10.0 | 25 of 25 |
| medium.com | 36.8 | 12.5 | 9.5 | 22 of 24 |
| open.spotify.com | 16.1 | 12.5 | 10.7 | 24 of 24 |
| github.com | 14.0 | 14.7 | 12.9 | 25 of 25 |
| duckduckgo.com | 15.2 | 15.2 | 12.3 | 25 of 25 |
| yahoo.com | 16.3 | 15.4 | 12.3 | 18 of 24 |
| washingtonpost.com | 15.8 | 16.4 | 13.8 | 18 of 24 |
| reddit.com | 27.1 | 18.9 | 5.7 | 23 of 25 |
| weather.com | 51.7 | 23.8 | 6.0 | 21 of 24 |
| pinterest.com | 23.9 | 27.4 | 22.5 | 23 of 24 |
| nytimes.com | 23.6 | 27.6 | 21.6 | 23 of 25 |
| theguardian.com | 28.8 | 28.6 | 13.7 | 25 of 25 |
| ebay.com | 43.6 | 40.6 | 24.8 | 21 of 25 |
| cnn.com | over 60 | 44.0 | 34.8 | 17 of 25 |
| bbc.com | 34.5 | 45.6 | 25.3 | 20 of 25 |
| npr.org | 44.1 | 48.3 | 34.3 | 20 of 25 |
| twitch.tv | 50.6 | 50.7 | 15.4 | 16 of 24 |
| theverge.com | 55.1 | over 60 | 25.0 | 6 of 24 |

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
