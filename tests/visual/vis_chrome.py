"""VIS-01 Chrome side: exact-viewport iframe wrapper, screenshot, DOM geometry dump.

Rules (validated, see work/VIS-01/validation.md):
  * the viewport is an <iframe> of exactly WxH CSS px in a window of (W+120, H+200); media queries and vw/vh resolve against the iframe;
  * --hide-scrollbars and --disable-lcd-text are mandatory (determinism), --force-device-scale-factor=1;
  * stdout/stderr go to files (an orphan crashpad child holding a pipe hangs subprocess.run on Windows), hard timeout, one retry;
  * only the launched process tree is killed, plus a sweep of processes whose command line carries this run's unique profile prefix.
    Never taskkill /IM chrome.exe.
"""
from __future__ import annotations

import html as htmllib
import json
import re
import shutil
import subprocess
import tempfile
import time
import uuid
from pathlib import Path

from vis_env import SetupError, kill_tree

LAUNCH_TIMEOUT = 120
GRID = 5

WRAPPER = r"""<!doctype html><html><head><meta charset="utf-8"></head>
<body style="margin:0;background:#fff"><iframe id="f" src="__SRC__" style="border:0;width:__W__px;height:__H__px;display:block"></iframe>
<script>
(function(){
const fr=document.getElementById('f');
const SCROLL=__SCROLL__,METRICS=__METRICS__,POINTS=__POINTS__,EXTRA=__EXTRA__,EDIT=__EDIT__;
function applyScroll(){
  const d=fr.contentDocument;
  for(const id of Object.keys(SCROLL)){const e=d.getElementById(id);if(e){e.scrollLeft=SCROLL[id][0];e.scrollTop=SCROLL[id][1];}}
  applyEdit();
}
// TEXT-EDIT P1: fixture key "edit" {id, ops:[{selection:[a,b]} | {type:"text"} | {backspace:n} | {delete:n}]} focuses the control and replays the operations through
// the editor commands a user triggers (setSelectionRange, insertText, delete = Backspace, forwardDelete); the engine side replays the same list through the host
// (VisCapture --edit / --edit-ops). Runs once; `null` for every other fixture, so nothing else changes.
let editDone=false;
function applyEdit(){
  if(!EDIT||editDone)return;
  const d=fr.contentDocument,e=d.getElementById(EDIT.id);
  if(!e)return;
  editDone=true;
  e.focus();
  for(const op of EDIT.ops||[]){
    if(op.selection)e.setSelectionRange(op.selection[0],op.selection[1]);
    if(op.type)d.execCommand('insertText',false,op.type);
    for(let i=0;i<(op.backspace||0);i++)d.execCommand('delete');
    for(let i=0;i<(op.delete||0);i++)d.execCommand('forwardDelete');
  }
}
const SKIP=new Set(['SCRIPT','STYLE','LINK','META','TITLE','TEMPLATE','HEAD','NOSCRIPT','BASE']);
function color(s){
  const n=(s.match(/-?[\d.]+(?:e-?\d+)?/g)||[]).map(Number);
  if(/^color\(/.test(s)){return [n[0]*255,n[1]*255,n[2]*255,n.length>3?n[3]:1];}
  return [n[0],n[1],n[2],n.length>3?n[3]:1];
}
function dump(){
  const d=fr.contentDocument,win=d.defaultView,out={ok:true,iw:win.innerWidth,ih:win.innerHeight,dpr:win.devicePixelRatio,elements:[],text:[],hits:[],fonts:{}};
  const keys=new Map();const refs=[];
  function hasText(e){const w=d.createTreeWalker(e,NodeFilter.SHOW_TEXT);let n;while(n=w.nextNode()){if(/\S/.test(n.textContent))return true;}return false;}
  function walk(e,path){
    if(SKIP.has(e.tagName))return;
    const cs=win.getComputedStyle(e);
    if(cs.display==='none')return;
    const key=e.id?('#'+e.id):path;
    keys.set(e,key);
    if(cs.display!=='contents'){
      const r=e.getBoundingClientRect();
      refs.push(e);
      out.elements.push({key:key,tag:e.tagName.toLowerCase(),px:r.x,py:r.y,pw:r.width,ph:r.height,hasText:hasText(e),
        style:{display:cs.display,position:cs.position,overflowX:cs.overflowX,overflowY:cs.overflowY,opacity:parseFloat(cs.opacity),
               color:color(cs.color),backgroundColor:color(cs.backgroundColor)}});
      // UA-C: opt-in extra computed properties (fixture key "style_extra"); absent for every other fixture so expected files stay byte identical.
      for(const p of EXTRA){out.elements[out.elements.length-1].style[p]=cs[p];}
    }
    let i=0;
    for(const c of e.children){walk(c,path+'>'+c.tagName.toLowerCase()+'['+i+']');i++;}
  }
  walk(d.body,'body');
  // x,y,w,h = layout box (transforms disabled, what the engine's LayoutBox reports); px,py,pw,ph = painted bounds (transforms applied)
  const st=d.createElement('style');st.textContent='*,*::before,*::after{transform:none!important;translate:none!important;rotate:none!important;scale:none!important}';
  d.head.appendChild(st);
  refs.forEach((e,i)=>{const r=e.getBoundingClientRect();const o=out.elements[i];o.x=r.x;o.y=r.y;o.w=r.width;o.h=r.height;
    // P0-07: an element whose text Chrome really ellipsizes. The key exists ONLY then (and only in a fresh dump, never in
    // an expected file written before this item), so every pre-existing record is byte identical. `cr` = content right edge.
    const cs=win.getComputedStyle(e);
    if(/ellipsis/.test(cs.textOverflow)&&cs.overflowX!=='visible'&&e.scrollWidth>e.clientWidth){
      o.ellipsis=true;o.cr=r.x+r.width-(parseFloat(cs.borderRightWidth)||0)-(parseFloat(cs.paddingRight)||0);}});
  st.remove();
  for(const [e,key] of keys){
    for(const n of e.childNodes){
      if(n.nodeType!==3||!/\S/.test(n.textContent))continue;
      const re=/\S+/g;let m;
      while((m=re.exec(n.textContent))){
        const rg=d.createRange();rg.setStart(n,m.index);rg.setEnd(n,m.index+m[0].length);
        // P0-06: a word that Chrome breaks across lines (overflow-wrap / word-break) has rects with several distinct
        // line tops; it is then split by grapheme cluster into one record per line segment, like the engine's pieces.
        // A word on one line keeps the single bounding rect, so every pre-existing expected file is unchanged.
        const tops=[];for(const q of rg.getClientRects()){if(!tops.some(t=>Math.abs(t-q.y)<1))tops.push(q.y);}
        if(tops.length>1){
          const segs=[];let off=m.index;
          const parts=(typeof Intl!=='undefined'&&Intl.Segmenter)?Array.from(new Intl.Segmenter(undefined,{granularity:'grapheme'}).segment(m[0]),s=>s.segment):Array.from(m[0]);
          for(const part of parts){
            const cr=d.createRange();cr.setStart(n,off);cr.setEnd(n,off+part.length);off+=part.length;
            const b=cr.getClientRects()[0]||cr.getBoundingClientRect();
            const last=segs[segs.length-1];
            if(last&&Math.abs(last.y-b.y)<1){last.text+=part;last.r=Math.max(last.r,b.x+b.width);last.x=Math.min(last.x,b.x);}
            else segs.push({text:part,x:b.x,y:b.y,r:b.x+b.width,h:b.height});
          }
          for(const s of segs)out.text.push({owner:key,text:s.text,x:s.x,y:s.y,w:s.r-s.x,h:s.h});
          continue;
        }
        const r=rg.getBoundingClientRect();
        out.text.push({owner:key,text:m[0],x:r.x,y:r.y,w:r.width,h:r.height});
      }
    }
  }
  // P0-11: scroll metrics. Present ONLY when the fixture declares `scroll` / `scroll_metrics` (never in a pre-existing expected file).
  if(METRICS){
    refs.forEach((e,i)=>{const o=out.elements[i];o.sw=e.scrollWidth;o.sh=e.scrollHeight;o.cw=e.clientWidth;o.ch=e.clientHeight;o.ox=e.scrollLeft;o.oy=e.scrollTop;});
    const de=d.documentElement;out.doc={sw:de.scrollWidth,sh:de.scrollHeight,ox:de.scrollLeft,oy:de.scrollTop};if(__CLASSIC__){out.doc.cw=de.clientWidth;out.doc.ch=de.clientHeight;out.doc.iw=win.innerWidth;out.doc.ih=win.innerHeight;}
  }
  // TEXT-EDIT P1: the focused control's scroll and selection, only when the fixture declares "edit" (never in a pre-existing expected file).
  if(EDIT){const e=d.getElementById(EDIT.id);if(e)out.edit={id:EDIT.id,sl:e.scrollLeft,ss:e.selectionStart,se:e.selectionEnd};}
  const W=win.innerWidth,H=win.innerHeight;
  for(let iy=0;iy<__GRID__;iy++)for(let ix=0;ix<__GRID__;ix++){
    const x=Math.floor(W*(ix*2+1)/(__GRID__*2)),y=Math.floor(H*(iy*2+1)/(__GRID__*2));
    const el=d.elementFromPoint(x,y);
    out.hits.push({x:x,y:y,key:(el&&keys.has(el))?keys.get(el):'html'});
  }
  for(const p of POINTS){const el=d.elementFromPoint(p[0],p[1]);out.hits.push({x:p[0],y:p[1],key:(el&&keys.has(el))?keys.get(el):'html'});}
  return out;
}
function emit(o){const p=document.createElement('pre');p.id='geo';p.textContent=JSON.stringify(o);document.body.appendChild(p);}
function go(){
  try{const d=fr.contentDocument;(d.fonts&&d.fonts.ready?d.fonts.ready:Promise.resolve()).then(()=>{try{applyScroll();emit(dump())}catch(e){emit({ok:false,error:String(e)})}});}
  catch(e){emit({ok:false,error:String(e)});}
}
let done=false;function once(){if(done)return;done=true;go();}
// the initial about:blank document is also 'complete': only the real load of the fixture counts
fr.addEventListener('load',()=>{if(fr.contentWindow.location.href!=='about:blank'){applyScroll();once();}});
if(fr.contentWindow.location.href!=='about:blank'&&fr.contentDocument.readyState==='complete'){applyScroll();once();}
})();
</script></body></html>
"""

FONT_PROBE = r"""<!doctype html><html><head><meta charset="utf-8"></head><body>
<script>
const fams=__FAMILIES__;const text='The quick brown fox jumps over the lazy dog 0123456789';
function w(css){const s=document.createElement('span');s.style.cssText='position:absolute;white-space:nowrap;font:'+css;s.textContent=text;document.body.appendChild(s);const r=s.getBoundingClientRect().width;s.remove();return r;}
const out={};
for(const f of fams){
  const a=w('16px "'+f+'",monospace'),b=w('16px "'+f+'",serif');
  out[f]={installed:Math.abs(a-b)<0.01&&document.fonts.check('16px "'+f+'"'),width:w('16px "'+f+'",monospace')};
}
const p=document.createElement('pre');p.id='geo';p.textContent=JSON.stringify({ok:true,fonts:out});document.body.appendChild(p);
</script></body></html>
"""


class Chrome:
    def __init__(self, exe: Path, work: Path):
        self.exe = exe
        self.run_id = uuid.uuid4().hex[:10]
        # wrappers/logs of this process live in a private directory: shards run in parallel on one --work-dir (VIS-02)
        self.work = work / "runs" / self.run_id
        self.prefix = f"aethervis_{self.run_id}_"
        self.counter = 0
        self.profiles: list[Path] = []

    # ------------------------------------------------------------------------------------------ process handling
    def _flags(self, profile: Path, w: int, h: int, dpr: float = 1, classic: bool = False, caret_still: bool = False) -> list[str]:
        # DPI-01: dpr (fixture "dpr" key, default 1) is the Chrome deviceScaleFactor; w,h stay logical (CSS px)
        # SCROLL-GUTTER: fixtures with "scrollbars":"classic" run WITHOUT --hide-scrollbars (Chrome reserves its real bars; the engine
        # opts into the classic scrollbar model). Every other fixture keeps the exact historic command line.
        factor = "1" if dpr == 1 else repr(float(dpr))
        return [str(self.exe), "--headless=new", "--disable-gpu", "--no-first-run", "--disable-extensions",
                f"--allow-file-access-from-files", f"--force-device-scale-factor={factor}", "--disable-lcd-text",
                *([] if classic else ["--hide-scrollbars"]),
                # TEXT-EDIT P1: fixtures with an "edit" key pin the caret phase (Blink runtime feature CaretBlinking, frame_caret.cc:171-173)
                *(["--disable-blink-features=CaretBlinking"] if caret_still else []),
                f"--user-data-dir={profile}", f"--window-size={w + 120},{h + 200}"]

    def _launch(self, args: list[str], out_file: Path | None, w: int, h: int, tag: str, dpr: float = 1, classic: bool = False,
                caret_still: bool = False) -> None:
        """One Chrome launch with a hard timeout and one retry. out_file receives stdout (dump-dom) when given."""
        last = ""
        for attempt in (1, 2):
            self.counter += 1
            profile = Path(tempfile.gettempdir()) / f"{self.prefix}{self.counter}"
            self.profiles.append(profile)
            log = self.work / "logs" / f"chrome-{tag}-{attempt}.err.txt"
            log.parent.mkdir(parents=True, exist_ok=True)
            stdout_path = out_file if out_file else self.work / "logs" / f"chrome-{tag}-{attempt}.out.txt"
            with open(stdout_path, "wb") as so, open(log, "wb") as se:
                p = subprocess.Popen(self._flags(profile, w, h, dpr, classic, caret_still) + args, stdout=so, stderr=se, stdin=subprocess.DEVNULL)
                try:
                    rc = p.wait(timeout=LAUNCH_TIMEOUT)
                    last = f"exit {rc}"
                    ok = True
                except subprocess.TimeoutExpired:
                    rc = None
                    ok = False
                    last = f"timeout after {LAUNCH_TIMEOUT}s"
                    kill_tree(p.pid)  # this tree only; never by image name and never after a normal exit (PID reuse)
            if ok:
                # normal exit: the process tree is gone, only drop this profile (the PowerShell/CIM sweep costs seconds per launch)
                self._remove_profiles([profile])
                return
            self.sweep()
        raise SetupError(f"Chrome launch failed twice ({tag}): {last}")

    def sweep(self) -> None:
        """Kill leftover processes of THIS run (command line contains the unique profile prefix) and remove the profiles."""
        # the pattern is assembled inside PowerShell so this process's own command line does not match it
        head, tail = self.prefix.split("_", 1)
        script = (f"$pat='*{head}'+'_{tail}*'; Get-CimInstance Win32_Process | Where-Object {{ $_.CommandLine -like $pat -and $_.ProcessId -ne $PID }} | "
                  "ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }")
        try:
            subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, timeout=60, check=False)
        except subprocess.TimeoutExpired:
            pass
        self._remove_profiles(list(self.profiles))

    def _remove_profiles(self, profiles: list[Path]) -> None:
        for prof in profiles:
            for _ in range(5):
                shutil.rmtree(prof, ignore_errors=True)
                if not prof.exists():
                    break
                time.sleep(0.3)
        self.profiles = [p for p in self.profiles if p.exists()]

    # ------------------------------------------------------------------------------------------ captures
    @staticmethod
    def _extract(dom_file: Path) -> dict:
        text = dom_file.read_text("utf-8", "replace")
        m = re.search(r'<pre id="geo">(.*?)</pre>', text, re.S)
        if not m:
            raise SetupError(f"Chrome DOM dump has no geometry block ({dom_file}); first bytes: {text[:200]!r}")
        return json.loads(htmllib.unescape(m.group(1)))

    def probe_fonts(self, families: list[str]) -> dict:
        page = self.work / "wrappers" / "font-probe.html"
        page.parent.mkdir(parents=True, exist_ok=True)
        page.write_text(FONT_PROBE.replace("__FAMILIES__", json.dumps(sorted(families))), encoding="utf-8")
        dom = self.work / "wrappers" / "font-probe.dom.txt"
        self._launch(["--virtual-time-budget=3000", "--dump-dom", page.as_uri()], dom, 400, 300, "fontprobe")
        return self._extract(dom)["fonts"]

    def capture(self, html: Path, w: int, h: int, tag: str, out_png: Path, scroll: dict | None = None, metrics: bool = False,
                points: list | None = None, dpr: float = 1, classic: bool = False, viewport_bar: bool = False,
                extra_style: list | None = None, edit: dict | None = None) -> dict:
        """Returns the geometry dict (CSS px); writes the screenshot cropped to exactly WxH CSS px = round(W*dpr) x round(H*dpr) device px at out_png.
        DPI-01: `dpr` > 1 runs Chrome with --force-device-scale-factor=dpr; geometry stays logical, the PNG is physical.
        P0-11: `scroll` = {element id: [x, y]} applied (scrollLeft/scrollTop) before the screenshot AND before the DOM dump (two launches);
        `metrics` adds sw/sh/cw/ch/ox/oy per element and `doc`; `points` = extra hit-test points [[x, y], ...] appended to `hits`."""
        from PIL import Image
        wrapper = self.work / "wrappers" / f"{tag}.html"
        wrapper.parent.mkdir(parents=True, exist_ok=True)
        wrapper.write_text(WRAPPER.replace("__SRC__", html.resolve().as_uri()).replace("__W__", str(w)).replace("__H__", str(h))
                           .replace("__GRID__", str(GRID)).replace("__SCROLL__", json.dumps(scroll or {}))
                           .replace("__CLASSIC__", "true" if classic else "false").replace("__METRICS__", "true" if metrics else "false").replace("__POINTS__", json.dumps(points or [])).replace("__EXTRA__", json.dumps(extra_style or [])).replace("__EDIT__", json.dumps(edit)),
                           encoding="utf-8")
        shot = self.work / "wrappers" / f"{tag}.full.png"
        shot.unlink(missing_ok=True)
        self._launch([f"--screenshot={shot}", wrapper.as_uri()], None, w, h, tag + "-shot", dpr, classic, caret_still=bool(edit))
        if not shot.is_file():
            raise SetupError(f"Chrome produced no screenshot for {tag}")
        im = Image.open(shot)
        pw, ph = round(w * dpr), round(h * dpr)
        if im.size[0] < pw or im.size[1] < ph:
            raise SetupError(f"Chrome screenshot {im.size} smaller than the viewport {pw}x{ph} ({tag})")
        out_png.parent.mkdir(parents=True, exist_ok=True)
        im.convert("RGB").crop((0, 0, pw, ph)).save(out_png)
        dom = self.work / "wrappers" / f"{tag}.dom.txt"
        self._launch(["--virtual-time-budget=3000", "--dump-dom", wrapper.as_uri()], dom, w, h, tag + "-geo", dpr, classic, caret_still=bool(edit))
        geo = self._extract(dom)
        if classic and not viewport_bar and geo.get("ok") and geo.get("doc") and geo["doc"].get("cw") != geo["doc"].get("iw"):
            # a classic fixture must not overflow the VIEWPORT unless it declares "viewport_scrollbar": true (the root bar is modelled since SCROLL-GUTTER 2/2)
            raise SetupError(f"classic-scrollbar fixture {tag} shows a viewport scrollbar (documentElement.clientWidth {geo['doc']['cw']} != innerWidth {geo['doc']['iw']}); keep the document within the viewport")
        if not geo.get("ok"):
            raise SetupError(f"Chrome geometry script failed for {tag}: {geo.get('error')}")
        if (geo["iw"], geo["ih"]) != (w, h) or abs(geo["dpr"] - dpr) > 1e-6:
            raise SetupError(f"Chrome iframe viewport is {geo['iw']}x{geo['ih']} dpr {geo['dpr']}, expected {w}x{h} dpr {dpr} ({tag})")
        return geo
