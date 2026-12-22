#!/usr/bin/env python3
"""The web platform tests' tree construction tests on the native hubbub.

    tree-construction.py DUMP DATA [SHOW [FILE]]

DUMP is tree-dump.c built against the native libraries, DATA a directory of
the .dat files in html/syntax/parsing/resources of the web platform tests,
which are not kept here. Prints SHOW failures, of the files whose names have
FILE in them, and the count. CHUNK=1 parses a byte at a time.

10 of 3583 fail: eight are of syntax not taken in here (processing
instructions, <selectedcontent>), one is two cases this reads as one, and in
one, an <input> straight in a <select>'s innerHTML, Chrome keeps it too.
"""
import glob, os, re, subprocess, sys

DUMP, DATA = os.path.abspath(sys.argv[1]), sys.argv[2]
show = int(sys.argv[3]) if len(sys.argv) > 3 else 0
only = sys.argv[4] if len(sys.argv) > 4 else ''
chunk=os.environ.get('CHUNK','0'); tot=bad=0; per={}
for f in sorted(glob.glob(DATA+'/**/*.dat',recursive=True)):
    n=os.path.relpath(f,DATA)
    if only and only not in n: continue
    txt=open(f,'rb').read().decode('utf-8','surrogatepass')
    for t in re.split(r'\n\n(?=#data\n)',txt.rstrip('\n')):
        if not t.startswith('#data\n'): continue
        parts=re.split(r'(?m)^(#(?:data|errors|new-errors|document-fragment|script-off|script-on|document))\n?',t)
        d={parts[i]:parts[i+1] for i in range(1,len(parts),2)}
        ctx=d['#document-fragment'].strip().replace(' ',':') if '#document-fragment' in d else '-'
        data=d['#data'][:-1]; want=d.get('#document','').rstrip('\n')
        modes=[1] if '#script-on' in d else [0] if '#script-off' in d else [0,1]
        for m in modes:
            tot+=1
            b=data.encode('utf-8','surrogatepass')
            try:
                p=subprocess.run([DUMP,chunk],input=b'%d %s %d\n'%(m,ctx.encode(),len(b))+b,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=5)
                got=p.stdout.decode('utf-8','replace').split('\f')[0].rstrip('\n')
                if p.returncode: got='CRASH %d'%p.returncode
            except subprocess.TimeoutExpired: got='HANG'
            if got!=want:
                bad+=1; per[n]=per.get(n,0)+1
                if bad<=show: print('--',n,'ctx',ctx,'script',m,'\n'+data+'\nWANT\n'+want+'\nGOT\n'+got)
                break
print(bad,'of',tot,per)
