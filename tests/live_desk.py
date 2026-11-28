"""Exercise two real PTYs, the native controls and project coordination with local fixtures."""
import argparse
import os
import shlex
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path, help="Configured Switchyard build directory")
stage = parser.parse_args().build.resolve(strict=True)
sys.path.insert(0,str(stage))
from studio import Studio
with tempfile.TemporaryDirectory(prefix="desk-acceptance-") as tmp:
    root=Path(tmp); repo=root/'project';repo.mkdir()
    os.environ["XDG_RUNTIME_DIR"] = str(root)
    os.environ["ARF_FLEET_HOME"]=str(root/'rooms')
    os.environ["PATH"]=str(stage)+os.pathsep+os.environ["PATH"]
    room=Studio(repo)
    worker=root/'writer';chief=root/'coordinator'
    worker.write_text("""#!/usr/bin/env python3
import subprocess,os,json,time
with open(os.environ['SWITCHYARD_EVENT_FILE'],'a') as f:
    for k,v in [('text','Outline ready'),('tool','Inspecting sources'),('edit','guide.md'),('policy','Confirm publication')]:
        print(json.dumps(dict(kind=k,title=v,detail=v)),file=f)
print("Writer online",flush=True)
while True:
    msg=subprocess.check_output(['switchyard-party','inbox'],text=True)
    if 'Review headings' in msg:
        subprocess.run(['switchyard-party','say','Worker received guidance'])
        break
    time.sleep(.25)
input()
""")
    chief.write_text("""#!/usr/bin/env python3
import subprocess
print("Coordinator online",flush=True)
input()
brief=subprocess.check_output(['switchyard-party','brief'],text=True)
if 'Prioritize documentation' in brief and 'guide.md' in brief:
    names=subprocess.check_output(['switchyard-party','who'],text=True).splitlines()
    worker=next(x for x in names if x.startswith('writer-'))
    subprocess.run(['switchyard-party','say','@'+worker,'Review headings'])
input()
""")
    for f in (worker,chief): f.chmod(0o755)
    sock=['tmux','-L','switchyard-check-'+str(os.getpid())]
    def key(*args):
        sp.run(sock+['send-keys',*args],check=True);time.sleep(.55)
    def expect(needle):
        for i in range(50):
            view=sp.check_output(sock+['capture-pane','-p'],text=True)
            if needle in view:return view
            time.sleep(.15)
        raise AssertionError((needle,view))
    def click(label):
        view=expect(label)
        line=next(l for l in view.splitlines() if 'Prose' in l and 'Tools' in l)
        y=view.splitlines().index(line)+1;x=line.index(label)+2
        raw=f'\x1b[<0;{x};{y}M\x1b[<0;{x};{y}m'.encode()
        key('-H',*[f'{b:02x}' for b in raw])
    try:
        room.launch(str(worker))
        room.launch(str(chief))
        sp.run(sock+['new-session','-d','-x','96','-y','29','exec '+shlex.join([str(stage/'switchyard'),'live','--tui',str(repo)])],check=True)
        expect("Writer online")
        for channel,content in [('Prose','Outline ready'),('Tools','Inspecting sources'),('Edits','guide.md'),('Policy','Confirm publication')]:
            click(channel);expect(content)
        click('Party');key('i');key('-l','Desk online');key('Enter');expect('Desk online')
        key('j');click('Chief');key('a');expect('Chief   coordinator-')
        key('i');key('-l','Prioritize documentation');key('Enter');expect('Mandate   Prioritize documentation')
        key('b');expect('Act as my project');key('Enter')
        click('Party');expect('Worker received guidance')
        click('Chief');expect('Review headings')
        print('PASS two live tmux agents, native channel clicks, Nocturne composer, chief briefing, party round trip and addressed guidance')
        key('q')
    finally:
        sp.run(sock+['kill-server'],capture_output=True)
        sp.run(['tmux','-L','switchyard','kill-session','-t','='+room.session],capture_output=True)
        room.pool.shutdown()
