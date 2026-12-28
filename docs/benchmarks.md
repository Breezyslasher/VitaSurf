# Benchmarks

How long pages take on a real PS Vita, over home Wi-Fi. The goal is every page
loaded and usable in under 20 seconds. Each older run, with what was learnt from
it, is in [benchmarks-history.md](benchmarks-history.md).

- [Latest run](#latest-run-28-december-2026-second-run)
- [Over time](#over-time)
- [Site by site](#site-by-site)
- [YouTube video](#youtube-video)
- [Against Sony's browser](#against-sonys-browser)
- [How it is measured](#how-it-is-measured)

## Latest run: 28 December 2026, second run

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

## Over time

The same test, build after build, with the same 27 sites. Blue is the median load, in
seconds; the red line is the 20 second goal.

```mermaid
%%{init: {"themeVariables": {"xyChart": {"plotColorPalette": "#4c8bf5, #e5534b"}}}}%%
xychart-beta
    title "Median load time, run by run"
    x-axis ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19"]
    y-axis "Seconds" 0 --> 25
    bar [23.5, 20.4, 12.7, 12.9, 14.4, 14.2, 12.9, 14.7, 13.9, 14.9, 13.9, 14.4, 16.4, 13.5, 14.4, 13.7, 14.9, 16.1, 19.1]
    line [20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20]
```

| Run | Build | Date (2026) | Loaded, of 27 | Median (s) | Within 20 s |
|---:|:---|:---|---:|---:|---:|
| **19** | **a1d68be** | **28 Dec** | **26** | **19.1** | **13** |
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
from run to run. All but the last two had the cache and the JIT off; two builds were run
a second time with the JIT on, which made no page faster beyond what runs differ by
(see the history). The medians are of the sites that loaded.

## Site by site

"Usual" is the median of nine runs up to 24 December, counting a site that did not
finish as over 60 seconds. "Finished" counts every run the site was in.

| Site | Latest (s) | Usual (s) | Best (s) | Finished |
|:---|---:|---:|---:|---:|
| stackoverflow.com | 1.6 | 1.3 | 1.2 | 23 of 23 |
| fandom.com | 1.9 | 2.0 | 1.0 | 22 of 22 |
| x.com | 3.3 | 2.5 | 1.8 | 22 of 22 |
| old.reddit.com | 20.6 | 7.9 | 4.5 | 23 of 23 |
| espn.com | 8.1 | 9.2 | 7.8 | 23 of 23 |
| apple.com | 8.9 | 10.6 | 8.7 | 22 of 23 |
| target.com | 12.5 | 10.8 | 9.7 | 22 of 22 |
| wikipedia.org | 10.6 | 10.9 | 9.8 | 23 of 23 |
| youtube.com | 9.1 | 11.2 | 6.2 | 23 of 23 |
| amazon.com | 13.4 | 11.3 | 10.0 | 23 of 23 |
| medium.com | 46.1 | 12.5 | 9.5 | 20 of 22 |
| open.spotify.com | 17.5 | 12.5 | 10.7 | 22 of 22 |
| github.com | 14.5 | 14.7 | 12.9 | 23 of 23 |
| duckduckgo.com | 15.2 | 15.2 | 12.3 | 23 of 23 |
| yahoo.com | 17.3 | 15.4 | 12.3 | 16 of 22 |
| washingtonpost.com | 21.3 | 16.4 | 13.8 | 16 of 22 |
| reddit.com | 26.9 | 18.9 | 5.7 | 21 of 23 |
| weather.com | 59.1 | 23.8 | 6.0 | 19 of 22 |
| pinterest.com | 26.8 | 27.4 | 22.5 | 21 of 22 |
| nytimes.com | 31.5 | 27.6 | 21.6 | 21 of 23 |
| theguardian.com | 30.0 | 28.6 | 13.7 | 23 of 23 |
| ebay.com | 48.7 | 40.6 | 24.8 | 19 of 23 |
| cnn.com | over 60 | 44.0 | 34.8 | 17 of 23 |
| bbc.com | 50.2 | 45.6 | 25.3 | 18 of 23 |
| npr.org | 39.8 | 48.3 | 34.3 | 18 of 23 |
| twitch.tv | 53.5 | 50.7 | 15.4 | 14 of 22 |
| theverge.com | 35.9 | over 60 | 25.0 | 4 of 22 |

fandom.com, stackoverflow.com and x.com send this browser a check or a cut-down page,
not the site itself, so their times say little.

## YouTube video

One video opened by its address. The video stops after about a minute because
YouTube's server stops sending it: it answers that it does not accept the page's
proof that a person is watching. [notes/media.md](notes/media.md) has what was tried.

| Build | Page | Loaded (s) | Longest freeze (s) | Video stopped at |
|:---|:---|---:|---:|---:|
| **e39e79f** | phone | **10.2** | not read | 1:02 |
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

**The site test** is in the Start menu. It loads each address in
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
