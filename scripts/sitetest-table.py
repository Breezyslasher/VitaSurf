#!/usr/bin/env python3
"""Turn a site test's log into docs/benchmarks.md's tables.

    scripts/sitetest-table.py LOG [EARLIER]

LOG is a log.txt with a finished "Site test" in it. EARLIER is another log,
or a JSON object of site to seconds (null: not finished), to compare with.
Writes the summary and the table to standard output, fastest first.
"""
import json
import re
import sys

LINE = re.compile(r'sitetest: \d+/\d+ (\S+) (loaded in (\d+) ms|did not finish|could not be fetched)(.*)')
PARTS = ('script', 'styles', 'layout', 'css', 'drawing')


def name(url):
    s = re.sub(r'^https?://(www\.)?|/$', '', url)
    return 'wikipedia.org' if s.startswith('en.m.wikipedia') else s.split('/')[0]


def read(path):
    text = open(path, errors='replace').read()
    if text.lstrip().startswith('{'):
        return {k: (v, {}) for k, v in json.loads(text).items()}
    out = {}
    for m in LINE.finditer(text):
        parts = {k: int(v) / 1000 for k, v in re.findall(r'(\w+) (\d+)[,;]', m[4] + ',')}
        parts['how'] = 'no answer' if m[2].startswith('could') else 'over 60'
        out[name(m[1])] = (int(m[3]) / 1000 if m[3] else None, parts)
    return out


def bar(sec):
    """a block for every 4 seconds, up to the test's 60"""
    return '█' * max(1, round((60 if sec is None else min(sec, 60)) / 4))


def median(v):
    v = sorted(v)
    n = len(v)
    return (v[n // 2] + v[(n - 1) // 2]) / 2 if n else 0


def main():
    run = read(sys.argv[1])
    was = read(sys.argv[2]) if len(sys.argv) > 2 else {}
    done = [t for t, _ in run.values() if t is not None]
    print('| Loaded | Median | Within 20 s | Did not finish in 60 s |')
    print('|:---:|:---:|:---:|:---:|')
    print('| **%d of %d** | **%.1f s** | **%d** | **%d** |\n' % (
        len(done), len(run), median(done), sum(t <= 20 for t in done),
        sum(p.get('how') == 'over 60' for t, p in run.values() if t is None)))
    print('| Site | Load (s) | | Before (s) | Change | Script | Styles | Layout | CSS | Drawing |')
    print('|:---|---:|:---|---:|---:|---:|---:|---:|---:|---:|')
    for site, (t, parts) in sorted(run.items(), key=lambda r: (r[1][0] is None, r[1][0] or 0)):
        old = was.get(site, (None, {}))[0]
        change = '%+.1f' % (t - old) if t is not None and old is not None else ''
        print('| %s | %s | `%s` | %s | %s | %s |' % (
            site, '**%.1f**' % t if t is not None else parts['how'],
            bar(t) if t is not None or parts['how'] == 'over 60' else ' ',
            '%.1f' % old if old is not None else 'over 60' if site in was else '', change,
            ' | '.join('%.1f' % parts[k] if k in parts else '' for k in PARTS)))


main()
