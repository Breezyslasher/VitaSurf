#!/usr/bin/env python3
"""Pages for text-tracks-test.sh: / has an audio element with <track>s and a
track of script's own, /film a video whose captions are drawn."""
import http.server
import os
import subprocess
import sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8947
FILES = {
    '/': ('text/html; charset=utf-8', r'''<!doctype html><title>tt</title><body>
<audio id=a><track id=t1 kind=captions label=One srclang=en src=t1.vtt default><track id=t2 kind=subtitles label=Two srclang=de src=bad.vtt></audio>
<video id=v></video><script>
const say=(k,v)=>console.log('tt: '+k+' | '+(typeof v==='string'?v:JSON.stringify(v)));const w=ms=>new Promise(r=>setTimeout(r,ms));
const E=f=>{try{return f()}catch(e){return e.name+': '+e.message}};
const D=(o,k)=>{const d=Object.getOwnPropertyDescriptor(o,k);return k+(d.get?(d.set?':rw':':r'):typeof d.value==='function'?':f'+d.value.length:':v')};
(async()=>{
for(const n of ['TextTrack','TextTrackCue','VTTCue','TextTrackList','TextTrackCueList'])if(n!=='VTTCue')say(n,window[n].length+' '+Object.getPrototypeOf(window[n].prototype)[Symbol.toStringTag]+' '+Object.getOwnPropertyNames(window[n].prototype).filter(k=>!/^(item)$/.test(k)).sort().map(k=>D(window[n].prototype,k)).join(' '));
const a=document.getElementById('a'),t1=document.getElementById('t1'),t2=document.getElementById('t2'),evs=[];
const L=a.textTracks;say('list',[String(L),L.length,L===a.textTracks,L[0]===t1.track,String(t1.track),L.getTrackById('t2')===t2.track,typeof L.item]);
['change','addtrack','removetrack'].forEach(n=>L.addEventListener(n,e=>evs.push(n+(e.track?':'+e.track.label:''))));
t1.addEventListener('load',()=>evs.push('t1 load '+t1.readyState));t2.onerror=()=>evs.push('t2 error '+t2.readyState);
say('track',[t1.track.kind,t1.track.label,t1.track.language,t1.track.id,t1.track.mode,t2.track.mode,t2.track.cues===null,t2.track.activeCues]);
await w(300);say('mode after a while',[t1.track.mode,t1.readyState,t2.track.mode,t2.readyState]);
// an audio to play
const sr=8000,n=sr*2.2,b=new DataView(new ArrayBuffer(44+n));const s=(o,x)=>[...x].forEach((c,i)=>b.setUint8(o+i,c.charCodeAt(0)));
s(0,'RIFF');b.setUint32(4,36+n,true);s(8,'WAVEfmt ');b.setUint32(16,16,true);b.setUint16(20,1,true);b.setUint16(22,1,true);b.setUint32(24,sr,true);b.setUint32(28,sr,true);b.setUint16(32,1,true);b.setUint16(34,8,true);s(36,'data');b.setUint32(40,n,true);for(let i=0;i<n;i++)b.setUint8(44+i,128);
a.muted=true;a.src=URL.createObjectURL(new Blob([b],{type:'audio/wav'}));
await w(600);say('chosen',[t1.track.mode,t1.readyState,t2.track.mode]);
const C=t1.track.cues;say('cues',C?C.length:'null');
for(let i=0;C&&i<C.length;i++){const c=C[i];say('cue '+i,[c.id,c.startTime,c.endTime,c.text,c.align,c.position,c.size,c.line,c.snapToLines,c.vertical,c.pauseOnExit]);
 const d=document.createElement('div');d.append(c.getCueAsHTML());say('html '+i,d.innerHTML.replace('?>','>'))}
say('getCueById',[C.getCueById('first')===C[0],C.getCueById('zz'),C.getCueById('')]);
t2.track.mode='hidden';await w(300);say('a bad file',[t2.readyState,t2.track.cues&&t2.track.cues.length]);
const x=a.addTextTrack('metadata','mine','fr');say('added',[x.mode,x.kind,x.label,x.language,x.id,x.cues.length,a.textTracks.length,a.textTracks[2]===x]);
const c1=new VTTCue(1,2,'b'),c2=new VTTCue(.3,.9,'a'),c3=new VTTCue(.3,1.5,'long');[c1,c2,c3].forEach(c=>x.addCue(c));
say('sorted',[...x.cues].map(c=>c.text));c1.startTime=.1;say('moved',[...x.cues].map(c=>c.text));c1.startTime=1;
say('addCue wrong',E(()=>x.addCue({})));say('removeCue wrong',E(()=>x.removeCue(new VTTCue(0,1,''))));
say('VTTCue()',E(()=>new VTTCue(1,2)));say('VTTCue NaN',E(()=>new VTTCue('x',2,'')));say('TextTrackCue()',E(()=>new TextTrackCue()));say('kind',E(()=>a.addTextTrack('what')));
const c=new VTTCue(0,Infinity,'z');say('fresh',[c.endTime===Infinity,c.track,c.line,c.position,c.size,c.align,c.snapToLines]);say('size 200',E(()=>c.size=200));c.align='nope';say('align',c.align);say('position',E(()=>c.position=-1));c.line='auto';c.line=5;say('line',c.line);
say('events so far',evs.splice(0));
[['t1',t1.track],['x',x]].forEach(([k,t])=>{t.addEventListener('cuechange',()=>evs.push(k+' change '+[...t.activeCues].map(c=>c.text.slice(0,6)).join('/')));[...t.cues].forEach(c=>{c.onenter=()=>evs.push('+'+c.text.slice(0,6));c.addEventListener('exit',()=>evs.push('-'+c.text.slice(0,6)))})});
t1.addEventListener('cuechange',()=>evs.push('t1 element'));c1.pauseOnExit=false;
await a.play().catch(e=>say('play',e.name));await new Promise(r=>{a.onended=r;setTimeout(r,5000)});await w(100);
say('enter exit',evs.filter(e=>/^[+-]/.test(e)));say('changes',evs.filter(e=>/^x change/.test(e)));say('element heard',evs.includes('t1 element'));evs.length=0;
a.currentTime=.55;await w(300);say('sought',[[...t1.track.activeCues].map(c=>c.text.slice(0,6)),[...x.activeCues].map(c=>c.text)]);
x.removeCue(c2);say('removed',[[...x.cues].map(c=>c.text),c2.track]);x.mode='disabled';say('disabled',[x.cues,x.activeCues]);
evs.length=0;t2.remove();await w(50);say('taken out',[a.textTracks.length,evs]);
say('done','')})().catch(e=>say('stopped',e+e.stack))</script>
'''),
    '/film': ('text/html; charset=utf-8', r'''<!doctype html><title>tv</title><body style="margin:0;background:#fff"><video id=v src=film.mp4 width=640 height=360 controls muted><track kind=captions default src=v.vtt></video><script>
v.addEventListener('loadeddata',()=>{v.currentTime=1.5});v.addEventListener('seeked',()=>setTimeout(()=>console.log('tt: ready '+[...v.textTracks[0].activeCues].length),500))</script>
'''),
    '/t1.vtt': ('text/vtt', '''WEBVTT - a title
Kind: captions

NOTE a comment
over two lines

STYLE
::cue { color: red }

first
00:00.200 --> 00:00.600 align:start position:10%,line-left size:50%
<v Ann>Hello <i.big>there</i> &amp; you &lt;x&gt;&nbsp;y

00:00:00.500 --> 00:00:01.000 line:0
Second
line two

bad --> 00:02.000
lost

3
00:01.200 --> 00:01.300 line:85%,end vertical:rl
short
00:01.250 --> 00:01.900
no blank before <00:01.400>timed <c.a.b>cls</c> <ruby>k<rt>r</rt></ruby> <x>unk</x>

00:61.000 --> 01:02.000
wrong

01:00:00.000 --> 02:00:00.000 region:x align:middle size:120%
far
'''),
    '/bad.vtt': ('text/vtt', '''nope

00:00.000 --> 00:01.000
x
'''),
    '/v.vtt': ('text/vtt', '''WEBVTT

00:01.000 --> 00:03.000
Hello <i>there</i>, this is a caption long enough that it has to go on to another line of the picture
Second

00:01.000 --> 00:03.000 line:0
Top &amp; centre
'''),
}


def film():
    """4 s of video, made with ffmpeg as media-server.py's is"""
    if len(sys.argv) < 3:
        return b''
    if not os.path.exists(sys.argv[2]):
        subprocess.call(['ffmpeg', '-loglevel', 'error', '-y', '-f', 'lavfi', '-i',
                         'testsrc2=size=320x180:rate=25', '-t', '4', '-c:v', 'libx264',
                         '-pix_fmt', 'yuv420p', '-movflags', '+faststart', sys.argv[2]])
    with open(sys.argv[2], 'rb') as f:
        return f.read()


FILM = film()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        kind, body = FILES.get(self.path, (None, ''))
        body = body.encode()
        if self.path == '/film.mp4':
            kind, body = 'video/mp4', FILM
        self.send_response(200 if kind else 404)
        self.send_header('Content-Type', kind or 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
