"""Switchyard's local interactive tmux transport and scoped event adapters."""
import collections
import concurrent.futures
import datetime
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import uuid
import unicodedata

PROVIDERS = ("claude", "codex", "agy", "gemini")
SOCKET = "switchyard"
CONTROL = re.compile(r"[\x00-\x08\x0b-\x1f\x7f-\x9f]")


def clean(value, limit=1500):
    return CONTROL.sub("", str(value)).expandtabs(4)[:limit]


def run(argv, cwd=None, data=None, check=True):
    proc = subprocess.run(argv, cwd=cwd, input=data, capture_output=True, timeout=8)
    if check and proc.returncode:
        raise ValueError(clean(proc.stderr.decode(errors="replace").strip()) or "Command failed")
    return proc.stdout.decode(errors="replace")


def tm(*args, **kwargs):
    return run(["tmux", "-L", SOCKET, "-f", "/dev/null", *args], **kwargs)


# tmux has already composed the terminal grid. Decode only its SGR attributes.
# Everything else (including OSC hyperlinks) is consumed without being replayed.
ESCAPE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]|\x1b(?:\]|P|\^|_).*?(?:\x07|\x1b\\|$)|\x1b[ -/]*[@-~]",re.S)
ANSI16 = (0x000000,0x800000,0x008000,0x808000,0x000080,0x800080,0x008080,0xc0c0c0,
          0x808080,0xff0000,0x00ff00,0xffff00,0x0000ff,0xff00ff,0x00ffff,0xffffff)


def palette(index):
    if not 0 <= index <= 255: return -1
    if index < 16: return ANSI16[index]
    if index >= 232: return (8+(index-232)*10)*0x010101
    ramp=(0,95,135,175,215,255)
    value=index-16
    return ramp[value//36]<<16 | ramp[(value//6)%6]<<8 | ramp[value%6]


def terminal_rows(capture):
    rows=[[]]
    fg=bg=-1
    reverse=bold=False
    basic_fg=None

    def append(text):
        parts=CONTROL.sub("",text).expandtabs(4).split("\n")
        for i,part in enumerate(parts):
            if i: rows.append([])
            if not part: continue
            front=fg
            if bold and basic_fg is not None: front=ANSI16[basic_fg+8]
            back=bg
            if reverse: front,back=(back if back>=0 else 0x10172a),(front if front>=0 else 0xabbfd7)
            rows[-1].append([part,front,back])

    end=0
    for match in ESCAPE.finditer(capture):
        append(capture[end:match.start()])
        end=match.end()
        seq=match.group()
        if not seq.startswith("\x1b[") or not seq.endswith("m"): continue
        params=seq[2:-1].replace(":2::",":2:").replace(":",";").split(";")
        if any(len(n)>3 or (n and not n.isdecimal()) for n in params):continue
        codes=[int(n or 0) for n in params]
        i=0
        while i<len(codes):
            c=codes[i];i+=1
            if c==0: fg=bg=-1;reverse=bold=False;basic_fg=None
            elif c==1: bold=True
            elif c==22: bold=False
            elif c in (7,27):reverse=c==7
            elif c==39: fg=-1;basic_fg=None
            elif c==49: bg=-1
            elif 30<=c<=37 or 90<=c<=97:
                basic_fg=c-30 if c<90 else None
                fg=palette(c-30 if c<90 else c-82)
            elif 40<=c<=47 or 100<=c<=107: bg=palette(c-40 if c<100 else c-92)
            elif c in (38,48) and i<len(codes):
                mode=codes[i];i+=1
                if mode==5 and i<len(codes):rgb=palette(codes[i]);i+=1
                elif mode==2 and i+3<=len(codes):
                    r,g,b=codes[i:i+3];i+=3
                    if max(r,g,b)>255:continue
                    rgb=r<<16 | g<<8 | b
                else:continue
                if c==38:fg=rgb;basic_fg=None
                else:bg=rgb
    append(capture[end:])
    while rows and not rows[-1]:rows.pop()
    return rows


def wrap_terminal(rows, width, origins=None):
    wrapped=[]
    for row_index,row in enumerate(rows):
        start_row=len(wrapped)
        current=[];used=0
        for text,fg,bg in row:
            start=0
            for i,ch in enumerate(text):
                cells=0 if unicodedata.combining(ch) else 2 if unicodedata.east_asian_width(ch) in ("W","F") else 1
                if cells and used+cells>width:
                    if start<i:current.append([text[start:i],fg,bg])
                    wrapped.append(current);current=[];start=i;used=0
                used+=cells
            if start<len(text):current.append([text[start:],fg,bg])
        wrapped.append(current)
        if origins is not None: origins.extend([row_index]*(len(wrapped)-start_row))
    return wrapped


def menu_options(lines):
    """Find the highlighted choice and its contiguous list of same-indent peers."""
    for active in range(len(lines)-1,-1,-1):
        match=re.fullmatch(r"( *)([❯›>]) (\S.*)",lines[active].rstrip())
        if not match: continue
        indent=len(match[1])+2
        def label(i):
            if i==active: return match[3]
            line=lines[i].rstrip()
            if line[:indent]==" "*indent and line[indent:indent+1].strip():
                return line[indent:]
            return ""
        start=end=active
        while start and label(start-1): start-=1
        while end+1<len(lines) and label(end+1): end+=1
        # Old menus in scrollback are text once a new message follows them.
        footer=[line.strip().lower() for line in lines[end+1:] if line.strip()]
        if len(footer)>2 or any(not re.search(r"\b(enter|esc|navigate)\b",line) for line in footer):
            continue
        names=[label(i) for i in range(start,end+1)]
        if len(names)<2 or len(set(names))!=len(names):continue
        numbered=all(re.match(rf"^{n}[.)]\s",name) for n,name in enumerate(names,1))
        trust=any("trust" in line.lower() for line in lines[max(0,start-18):start])
        if numbered or (trust and any("trust" in name.lower() for name in names)):
            return start,active,names
    return 0,0,[]


def summarize(value):
    return clean(value if isinstance(value, str) else json.dumps(value, ensure_ascii=False), 900)


class Lane:
    def __init__(self, pane, cli, ident):
        self.pane, self.cli, self.ident = pane, cli, ident
        self.events = collections.deque(maxlen=128)
        self.score = collections.deque(maxlen=52)
        self.serial = 0
        self.usage = collections.OrderedDict()
        self.reports = collections.deque(maxlen=24)
        self.log_time = None
        self.screen = ""
        self.colors = []
        self.path = None
        self.offset = 0
        self.search_at = 0
        self.seen = collections.OrderedDict()
        self.dead = False
        self.pid = 0
        self.event("life", "Session opened", cli)

    def event(self, kind, title, detail=""):
        self.events.append([self.log_time or time.strftime("%H:%M:%S"), kind, clean(title, 140), summarize(detail)])
        self.mark(kind, title, detail)

    def mark(self,kind,title,detail):
        self.serial+=1
        self.score.append((self.serial, kind, self.log_time or time.strftime("%H:%M:%S"),clean(title,140),summarize(detail)))

    def count(self, key, usage):
        tally = (usage.get("input_tokens"), usage.get("output_tokens"))
        if self.usage.get(key) == tally or not any(isinstance(n, int) for n in tally):
            return
        previous = self.usage.get(key,(0,0))
        self.usage[key] = tally
        out=tally[1]
        if isinstance(out,int):
            added=max(0,out-(previous[1] or 0))
            if added:self.reports.append((self.log_time or time.strftime("%H:%M:%S"),added))
        if len(self.usage) > 128:
            self.usage.popitem(last=False)
        self.event("usage", "Usage reported", f"Input {tally[0]}   Output {tally[1]}")

    def call(self, name, args):
        kind = "plan" if name.lower() in {"update_plan","todowrite","taskcreate","taskupdate","write_todos"} else "tool"
        if kind=="plan":
            if isinstance(args,str):
                try: args=json.loads(args)
                except ValueError: pass
            if isinstance(args,dict):
                steps=args.get("plan") or args.get("todos")
                if isinstance(steps,list):
                    marks={"completed":"✓","in_progress":"◉","pending":"○"}
                    args="\n".join(marks.get(s.get("status"),"·")+"  "+str(s.get("step") or s.get("content",""))
                                   for s in steps if isinstance(s,dict))
        self.event(kind, name, args)

    def new_record(self, key, value):
        if self.seen.get(key)==value: return False
        self.seen[key]=value
        if len(self.seen)>400:self.seen.popitem(last=False)
        return True

    def record(self, rec):
        if not isinstance(rec, dict):
            return
        msg = rec.get("message") or {}
        if self.cli == "claude" and isinstance(msg, dict):
            for block in msg.get("content", []) if isinstance(msg.get("content"),list) else []:
                if not isinstance(block, dict):
                    continue
                typ = block.get("type")
                if typ == "tool_use":
                    self.call(block.get("name","Tool"), block.get("input", {}))
                elif typ == "tool_result":
                    self.event("result", "Tool failed" if block.get("is_error") else "Tool returned", block.get("content",""))
                elif typ == "text" and rec.get("type") == "assistant":
                    self.event("text","Claude",block.get("text",""))
            if msg.get("id") and isinstance(msg.get("usage"), dict):
                self.count(msg["id"],msg["usage"])
        elif self.cli=="gemini" and rec.get("type")=="gemini":
            ident=rec.get("id","")
            body=rec.get("content")
            if body and self.new_record(("message",ident),summarize(body)):
                self.event("text","Gemini",body)
            for item in rec.get("toolCalls",[]):
                key=item.get("id","")
                if self.new_record(("call",key),True):self.call(item.get("name","Tool"),item.get("args",{}))
                if item.get("result") is not None and self.new_record(("result",key),summarize(item["result"])):
                    self.event("result","Tool returned",item["result"])
            tok=rec.get("tokens") or {}
            if ident and tok:self.count(ident,{"input_tokens":tok.get("input"),"output_tokens":tok.get("output")})
        elif self.cli not in PROVIDERS or self.cli=="agy":
            kind=rec.get("kind")
            if kind=="usage":self.count(str(rec.get("id","session total")),rec)
            elif kind=="tool":self.call(rec.get("title","Tool"),rec.get("detail",""))
            elif kind in {"plan","result","text"}: self.event(kind,rec.get("title",kind),rec.get("detail",""))
        elif self.cli == "codex":
            item = rec.get("payload",{})
            if not isinstance(item,dict):
                return
            typ = item.get("type")
            if typ in {"function_call","custom_tool_call"}:
                self.call(item.get("name","Tool"),item.get("arguments",item.get("input","")))
            elif typ in {"function_call_output","custom_tool_call_output"}:
                self.event("result","Tool returned",item.get("output",""))
            elif typ == "agent_message":
                self.event("text","Codex",item.get("message",""))
            elif typ == "token_count":
                usage = (item.get("info") or {}).get("total_token_usage") or {}
                self.count("session total",usage)

    def locate(self):
        if self.cli == "claude":
            root = Path(os.getenv("CLAUDE_CONFIG_DIR",Path.home()/".claude"))/"projects"
            return next(root.glob(f"*/{self.ident}.jsonl"), None)
        if self.cli=="gemini":
            for path in (Path.home()/".gemini"/"tmp").glob(f"*/chats/session-*-{self.ident[:8]}.jsonl"):
                try:
                    with path.open("rb") as f:meta=json.loads(f.readline())
                    if (meta.get("$set") or meta).get("sessionId")==self.ident:return path
                except (ValueError,OSError):continue
        if self.cli not in ("claude","codex","gemini"):
            path=runtime_dir()/(self.ident+".jsonl")
            return path if path.exists() else None
        if self.cli == "codex":
            # Inspect only descriptors owned by this pane's process tree.
            queue = [self.pid]
            seen = set()
            while queue and len(seen)<100:
                pid = queue.pop()
                if pid in seen: continue
                seen.add(pid)
                proc = Path("/proc")/str(pid)
                try:
                    for fd in (proc/"fd").iterdir():
                        try: path = fd.readlink()
                        except OSError: continue
                        if path.name.startswith("rollout-") and path.suffix == ".jsonl":
                            return path
                    for children in proc.glob("task/*/children"):
                        queue.extend(int(n) for n in children.read_text().split())
                except OSError:
                    continue
        return None

    def poll_log(self):
        if not self.path and time.monotonic() >= self.search_at:
            self.search_at=time.monotonic()+2
            self.path=self.locate()
        if self.path:
            try:
                with self.path.open("rb") as stream:
                    stream.seek(self.offset)
                    for _ in range(80):
                        line=stream.readline()
                        if not line.endswith(b"\n"): break
                        self.offset=stream.tell()
                        try:
                            rec=json.loads(line)
                            stamp=rec.get("timestamp","")
                            if stamp:
                                try:self.log_time=datetime.datetime.fromisoformat(stamp.replace("Z","+00:00")).astimezone().strftime("%H:%M:%S")
                                except ValueError: pass
                            self.record(rec)
                        except (ValueError,TypeError,AttributeError): continue
                        finally:self.log_time=None
            except OSError: self.path=None


def workspace(repo):
    if not shutil.which("git"):
        return "Git is unavailable."
    probe=subprocess.run(["git","-C",repo,"rev-parse","--is-inside-work-tree"],capture_output=True,timeout=5)
    if probe.returncode: return "This directory has no Git worktree."
    status=run(["git","--no-optional-locks","status","--short","--untracked-files=normal"],cwd=repo)
    if not status: return "Working tree clean."
    args=["git","--no-pager","diff","--no-color","--no-ext-diff","--no-textconv"]
    def excerpt(extra):
        with subprocess.Popen(args+extra,cwd=repo,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL) as proc:
            chunk=proc.stdout.read(20001)
            if len(chunk)>20000:
                proc.terminate()
                return chunk[:20000].decode(errors="replace")+"\n… patch excerpt ends here"
            return chunk.decode(errors="replace")
    staged=excerpt(["--cached","--"])
    working=excerpt(["--"])
    parts=["WORKSPACE FILES",status.rstrip()]
    if staged: parts.extend(["","STAGED",staged.rstrip()])
    if working: parts.extend(["","UNSTAGED",working.rstrip()])
    return clean("\n".join(parts),24000)


def runtime_dir():
    return Path(os.getenv("XDG_RUNTIME_DIR",Path.home()/".cache"))/"switchyard"


class Studio:
    def __init__(self, repo):
        self.repo=str(Path(repo).resolve(strict=True))
        self.session="yard-"+hashlib.sha256(os.fsencode(self.repo)).hexdigest()[:14]
        self.lanes={}
        self.selected=None
        self.lens="terminal"
        self.pinned=None
        self.notice="1–4 launch    j/k agent    Tab views    g window    q detach"
        self.scroll=0
        self.width=78
        self.available=[cli for cli in PROVIDERS if shutil.which(cli)]
        self.pool=concurrent.futures.ThreadPoolExecutor(max_workers=1)
        self.git_task=None
        self.git_at=0
        self.patch="Reading working tree…"
        self.last=None

    def launch(self, cli, model=""):
        binary=shutil.which(cli)
        if not binary: raise ValueError(f"{cli} is not installed on PATH.")
        ident=str(uuid.uuid4())
        argv=[binary]
        if cli in ("claude","gemini"): argv+=["--session-id",ident]
        if cli=="codex": argv+=["--no-daemon"]
        if model:
            if cli not in PROVIDERS: raise ValueError("Set the model in this CLI’s native terminal.")
            argv+=["--model",model]
        runtime=runtime_dir()
        runtime.mkdir(mode=0o700,parents=True,exist_ok=True)
        with (runtime/(self.session+".lock")).open("a") as lock:
            fcntl.flock(lock,fcntl.LOCK_EX)
            exists=subprocess.run(["tmux","-L",SOCKET,"has-session","-t","="+self.session],capture_output=True).returncode==0
            command=["new-window","-t",self.session+":"] if exists else ["new-session","-s",self.session,"-x","90","-y","28"]
            # More than one argv element after -- forces tmux execvp, never a shell command.
            pane=tm(*command,"-d","-P","-F","#{pane_id}","-n",Path(cli).name,"-c",self.repo,
                    "--","/usr/bin/env","TERM=tmux-256color","COLORTERM=truecolor","SWITCHYARD_EVENT_FILE="+str(runtime/(ident+".jsonl")),"PARTY_SESSION="+self.session,"PARTY_NAME="+Path(cli).name+"-"+ident[:8],*argv).strip()
            tm("bind-key","-n","F12","detach-client")
            tm("set-option","-p","-t",pane,"@yard-cli",cli)
            tm("set-option","-p","-t",pane,"@yard-id",ident)
            tm("set-window-option","-t",pane,"remain-on-exit","on")
        self.selected=pane
        self.pinned=None
        self.lens="terminal"
        self.scroll=0
        self.notice="j/k agent   ←/→ signals   i write   t attach   Tab views"

    def inventory(self):
        rows=tm("list-panes","-s","-t","="+self.session,"-F",
                "#{pane_id}\t#{@yard-cli}\t#{@yard-id}\t#{pane_pid}\t#{pane_dead}\t#{pane_dead_status}\t#{window_id}",check=False)
        observed=set()
        for line in rows.splitlines():
            fields=line.split("\t")
            if len(fields)!=7:continue
            pane,cli,ident,pid,dead,status,window=fields
            if not cli or not ident: continue
            observed.add(pane)
            if pane not in self.lanes or self.lanes[pane].ident!=ident:
                self.lanes[pane]=Lane(pane,cli,ident)
            lane=self.lanes[pane]
            lane.pid=int(pid);lane.window=window
            colors=terminal_rows(tm("capture-pane","-e","-p","-J","-t",pane,"-S","-60",check=False))
            if colors!=lane.colors:
                lane.colors=colors
                screen="\n".join("".join(run[0] for run in row) for row in colors)
                if screen!=lane.screen:
                    lane.screen=screen
                    lane.mark("screen","Terminal changed",screen[-850:])
            if dead=="1" and not lane.dead:lane.event("life","Process exited",status)
            lane.dead=dead=="1"
            lane.poll_log()
        for pane in set(self.lanes)-observed:del self.lanes[pane]
        if self.selected not in self.lanes:self.selected=next(iter(self.lanes),None)

    def send(self, msg):
        lane=self.lanes.get(self.selected)
        if not lane or lane.dead:raise ValueError("Choose a running agent first.")
        if not msg.strip():return
        name="yard-"+uuid.uuid4().hex
        tm("load-buffer","-b",name,"-",data=msg.encode())
        try:
            tm("paste-buffer","-p","-d","-b",name,"-t",lane.pane)
            tm("send-keys","-t",lane.pane,"Enter")
        finally:
            tm("delete-buffer","-b",name,check=False)
        lane.event("input","You",msg)
        self.scroll=0
        self.notice=f"Input delivered to {lane.cli}."

    def command(self, cmd):
        op=cmd["op"]; val=cmd.get("value","")
        if op in ("key","option"):
            lane=self.lanes.get(self.selected)
            if (not lane or lane.dead or cmd.get("target")!=lane.ident or
                self.lens!="terminal" or self.scroll):
                raise ValueError("Return to the selected agent’s live terminal to interact.")
            if op=="key":
                if val not in ("Up","Down","Left","Right","Enter"):return
                tm("send-keys","-t",lane.pane,val)
            else:
                # Only the current visible pane can receive a selection from the mirror.
                lines=tm("capture-pane","-p","-J","-t",lane.pane).splitlines()
                start,active,names=menu_options(lines)
                if val not in names or names!=cmd.get("options"):
                    raise ValueError("The menu changed. Select again in the current view.")
                distance=start+names.index(val)-active
                if distance:tm("send-keys","-t",lane.pane,*(["Down" if distance>0 else "Up"]*abs(distance)))
                self.notice="Selection highlighted. Press Enter to confirm."
        elif op=="launch": self.launch(val,cmd.get("model",""))
        elif op=="send":
            if cmd.get("target")!=self.selected: raise ValueError("Agent selection changed. Submit a new message to this agent.")
            self.send(val)
        elif op=="select":
            self.pinned=None
            panes=list(self.lanes)
            if panes:
                self.selected=panes[(panes.index(self.selected)+int(val))%len(panes)]
                self.scroll=0
        elif op=="pick":
            pane,serial=val.split("|",1)
            if pane in self.lanes:
                self.selected=pane;self.scroll=0
                self.pinned=next((m for m in self.lanes[pane].score if m[0]==int(serial)),None)
                self.lens="events" if self.pinned else "terminal"
        elif op=="step":
            lane=self.lanes.get(self.selected)
            if lane and lane.score:
                marks=list(lane.score)
                i=next((n for n,m in enumerate(marks) if self.pinned and m[0]==self.pinned[0]),len(marks))
                self.pinned=marks[min(len(marks)-1,max(0,i+int(val)))]
                self.lens="events";self.scroll=0
        elif op=="lens":self.lens=val;self.pinned=None;self.scroll=0
        elif op=="scroll":self.scroll=max(0,self.scroll+int(val))
        elif op=="latest":self.scroll=0
        elif op=="width":self.width=max(4,min(800,int(val)))

    def snapshot(self):
        self.inventory()
        if self.lens=="files":
            if self.git_task and self.git_task.done():
                try:self.patch=self.git_task.result()
                except Exception as e:self.patch=clean(e)
                self.git_task=None
            if not self.git_task and time.monotonic()>=self.git_at:
                self.git_at=time.monotonic()+2
                self.git_task=self.pool.submit(workspace,self.repo)
        lane=self.lanes.get(self.selected)
        label={"terminal":"Terminal stream","events":"Event ledger","plan":"Scaffolding","usage":"Token ledger","files":"Workspace diff"}[self.lens]
        if self.pinned and lane:
            seq,kind,at,title,detail=self.pinned
            label="Signal inspection"
            body=f"{at}  {kind.upper()}  {title}\n\n{detail}\n\n← previous   → next   s live stream"
        elif self.lens=="files":body=self.patch
        elif not lane:
            body="Launch an interactive session\n\n"+"   ·   ".join(self.available)+"\n\n1–4 launch    j/k select an agent\ni write a message    t take the terminal\nTab cycles streams, tools, plans, tokens and diffs."
        elif self.lens=="terminal":body=lane.screen or "Waiting for terminal output…"
        elif self.lens=="usage":
            body="Provider-reported tokens\n\n"
            if lane.usage:
                if lane.reports:
                    peak=max(n for _,n in lane.reports)
                    body+="OUTPUT BETWEEN REPORTS\n"
                    for at,amount in list(lane.reports)[-6:]:
                        body+=f"{at}   {'▰'*max(1,round(18*amount/peak))}  +{amount}\n"
                    body+="\n"
                for key,(inp,out) in reversed(list(lane.usage.items())):
                    body+=f"{key}  ·  {inp} input  /  {out} output\n"
            else: body+="Waiting for provider usage." if lane.cli in ("claude","codex","gemini") else "No usage report from this CLI. Its terminal stream is live."
        else:
            items=[(at,k,title,detail) for at,k,title,detail in lane.events if self.lens!="plan" or k=="plan"]
            body="\n".join(f"{at}  {k.upper()}  {title}\n{detail}" for at,k,title,detail in reversed(items))
            if not body:body="No plan or task tool has been reported in this session."
        lines=[]
        for raw in body.splitlines():
            fragment=[];width=0
            for ch in raw:
                span=0 if unicodedata.combining(ch) else 2 if unicodedata.east_asian_width(ch) in ("W","F") else 1
                if width+span>self.width:
                    lines.append("".join(fragment));fragment=[];width=0
                fragment.append(ch);width+=span
            lines.append("".join(fragment))
        if not lines:lines=[""]
        colors=[];hits=[];options=[]
        if self.lens=="terminal" and lane and lane.colors:
            origins=[]
            screen_lines=lane.screen.splitlines()
            start,_,options=menu_options(screen_lines)
            extent=len(lane.colors)
            if options:
                while extent and not any(text.strip() for text,_,_ in lane.colors[extent-1]):
                    extent-=1
            colors=wrap_terminal(lane.colors[:extent],self.width,origins)
            self.scroll=min(self.scroll,len(colors)-1)
            stop=len(colors)-self.scroll
            visible=slice(max(0,stop-80),stop)
            colors=colors[visible]
            hits=[i-start if start<=i<start+len(options) else -1 for i in origins[visible]]
            lines=["".join(run[0] for run in row) for row in colors]
        else:
            self.scroll=min(self.scroll,len(lines)-1)
            lines=lines[self.scroll:self.scroll+80]
        return {"lanes":[{"name":Path(p.cli).name,"id":p.pane,"score":[m[1] for m in p.score],"first":p.serial-len(p.score)+1,"dead":p.dead} for p in self.lanes.values()],
                "name":Path(lane.cli).name if lane else "", "selected":self.selected or "", "view":self.lens,"label":label,
                "body":"\n".join(lines),"colors":colors,"hits":hits,"options":options,
                "instance":lane.ident if lane else "","notice":self.notice,"session":self.session,
                "target":self.session+":"+lane.window if lane and not lane.dead else "",
                "pin":self.pinned[0] if self.pinned else 0,"directory":Path(self.repo).name or self.repo,"available":self.available,"scroll":self.scroll}

    def loop(self):
        # Read in one dedicated thread so buffered readline cannot hide a second command from select.
        import queue, threading
        commands=queue.Queue()
        def reader():
            for line in sys.stdin.buffer:
                try: commands.put(json.loads(line))
                except ValueError:continue
            commands.put(None)
        threading.Thread(target=reader,daemon=True).start()
        while True:
            try:
                state=self.snapshot()
                if state!=self.last:
                    print(json.dumps(state,ensure_ascii=True),flush=True)
                    self.last=state
                try:cmd=commands.get(timeout=.38)
                except queue.Empty:continue
                if cmd is None:break
                self.command(cmd)
            except (ValueError,OSError,subprocess.SubprocessError) as e:
                self.notice=clean(e)
                if not shutil.which("tmux"):
                    raise SystemExit("Switchyard Live requires tmux on PATH.")
        self.pool.shutdown(wait=False,cancel_futures=True)


if __name__=="__main__":
    Studio(sys.argv[1]).loop()
