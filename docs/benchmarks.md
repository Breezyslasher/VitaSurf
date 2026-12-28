# Benchmarks

How long pages take on a real PS Vita, over home Wi-Fi. The goal is every page
loaded and usable in under 20 seconds. Each older run, with what was learnt from
it, is in [benchmarks-history.md](benchmarks-history.md).

- [Latest run](#latest-run-28-december-2026)
- [Over time](#over-time)
- [Site by site](#site-by-site)
- [YouTube video](#youtube-video)
- [Against Sony's browser](#against-sonys-browser)
- [How it is measured](#how-it-is-measured)

## Latest run: 28 December 2026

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

## Over time

The same test, build after build, with the same 27 sites. Blue is the median load, in
seconds; the red line is the 20 second goal.

```mermaid
%%{init: {"themeVariables": {"xyChart": {"plotColorPalette": "#4c8bf5, #e5534b"}}}}%%
xychart-beta
    title "Median load time, run by run"
    x-axis ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18"]
    y-axis "Seconds" 0 --> 25
    bar [23.5, 20.4, 12.7, 12.9, 14.4, 14.2, 12.9, 14.7, 13.9, 14.9, 13.9, 14.4, 16.4, 13.5, 14.4, 13.7, 14.9, 16.1]
    line [20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20]
```

| Run | Build | Date (2026) | Loaded, of 27 | Median (s) | Within 20 s |
|---:|:---|:---|---:|---:|---:|
| **18** | **bd281e8** | **28 Dec** | **22** | **16.1** | **13** |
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
from run to run. All but the latest had the cache and the JIT off; two builds were run
a second time with the JIT on, which made no page faster beyond what runs differ by
(see the history). The medians are of the sites that loaded.

## Site by site

"Usual" is the median of the nine runs before the latest, counting a site that did not
finish as over 60 seconds. "Finished" counts every run the site was in.

| Site | Latest (s) | Usual (s) | Best (s) | Finished |
|:---|---:|---:|---:|---:|
| stackoverflow.com | 1.7 | 1.3 | 1.2 | 22 of 22 |
| fandom.com | 1.4 | 2.0 | 1.0 | 21 of 21 |
| x.com | 4.2 | 2.5 | 1.8 | 21 of 21 |
| old.reddit.com | 37.1 | 7.9 | 4.5 | 22 of 22 |
| espn.com | 10.7 | 9.2 | 7.8 | 22 of 22 |
| apple.com | 10.8 | 10.6 | 8.7 | 21 of 22 |
| target.com | 15.1 | 10.8 | 9.7 | 21 of 21 |
| wikipedia.org | 10.9 | 10.9 | 9.8 | 22 of 22 |
| youtube.com | 11.0 | 11.2 | 6.2 | 22 of 22 |
| amazon.com | 15.5 | 11.3 | 10.0 | 22 of 22 |
| medium.com | over 60 | 12.5 | 9.5 | 19 of 21 |
| open.spotify.com | 14.8 | 12.5 | 10.7 | 21 of 21 |
| github.com | 17.2 | 14.7 | 12.9 | 22 of 22 |
| duckduckgo.com | 16.7 | 15.2 | 12.3 | 22 of 22 |
| yahoo.com | 23.3 | 15.4 | 12.3 | 15 of 21 |
| washingtonpost.com | no answer | 16.4 | 13.8 | 15 of 21 |
| reddit.com | 29.6 | 18.9 | 5.7 | 20 of 22 |
| weather.com | 11.0 | 23.8 | 6.0 | 18 of 21 |
| pinterest.com | 33.8 | 27.4 | 22.5 | 20 of 21 |
| nytimes.com | 42.3 | 27.6 | 21.6 | 20 of 22 |
| theguardian.com | 37.0 | 28.6 | 13.7 | 22 of 22 |
| ebay.com | 26.3 | 40.6 | 24.8 | 18 of 22 |
| cnn.com | over 60 | 44.0 | 34.8 | 17 of 22 |
| bbc.com | 37.1 | 45.6 | 25.3 | 17 of 22 |
| npr.org | 50.7 | 48.3 | 34.3 | 17 of 22 |
| twitch.tv | over 60 | 50.7 | 15.4 | 13 of 21 |
| theverge.com | over 60 | over 60 | 25.0 | 3 of 21 |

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
