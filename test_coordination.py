import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from studio import Lane, Studio


class Coordination(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.env=patch.dict(os.environ,ARF_FLEET_HOME=tmp.name)
        self.env.start()
        self.addCleanup(self.env.stop)
        self.studio=Studio(tmp.name)
        self.addCleanup(self.studio.pool.shutdown)
        self.worker=Lane("%1","claude","aaaaaaaa")
        self.chief=Lane("%2","codex","bbbbbbbb")
        for lane in (self.worker,self.chief):
            lane.window="@"+lane.pane[1:]
            self.studio.lanes[lane.pane]=lane
        self.studio.selected="%1"
        self.studio.inventory=lambda: None

    def command(self,op,value="",**extra):
        self.studio.command(dict(op=op,value=value,**extra))

    def body(self,view):
        self.command("lens",view)
        return self.studio.snapshot()["body"]

    def cli(self,lane,*args):
        return subprocess.check_output([sys.executable,str(Path(__file__).with_name("room.py")),*args],
                   env={**os.environ,"PARTY_SESSION":self.studio.session,"PARTY_NAME":lane.alias},text=True)

    def test_channels_and_associated_results(self):
        for block in [{"type":"text","text":"Worker prose"},{"type":"tool_use","name":"Read","id":"r","input":{"path":"spec.md"}},
                      {"type":"tool_use","name":"Edit","id":"w","input":{"file_path":"page.md","new_string":"raw patch content"}},
                      {"type":"tool_result","tool_use_id":"w","content":"edit complete"}]:
            self.worker.record({"type":"assistant","message":{"content":[block]}})
        self.worker.record({"type":"permission_request","request":"network access"})
        expected={"prose":"Worker prose","edits":"page.md","tools":"spec.md","policy":"network access"}
        for view,needle in expected.items():
            body=self.body(view)
            self.assertIn(needle,body)
            for other in set(expected.values())-{needle}: self.assertNotIn(other,body)
        self.assertIn("edit complete",self.body("edits"))
        self.assertNotIn("raw patch content",self.body("edits"))

    def test_watch_brief_inbox_and_persistence(self):
        self.worker.event("edit","Edit","guide.md")
        self.studio.selected="%2"
        self.command("appoint",target=self.chief.ident)
        self.command("mandate","Report documentation changes")
        self.body("chief")
        brief=self.cli(self.chief,"brief")
        for item in ("Report documentation changes","guide.md",self.worker.alias):
            self.assertIn(item,brief)
        self.worker.event("text","Worker","Between calls")
        self.studio.snapshot()
        self.assertIn("Between calls",self.cli(self.chief,"watch","--timeout","1"))
        self.cli(self.chief,"say","@"+self.worker.alias,"Check headings")
        self.assertIn("Check headings",self.cli(self.worker,"inbox"))
        self.assertNotIn("Check headings",self.cli(self.chief,"inbox"))
        self.assertIn("Check headings",self.body("party"))
        self.assertIn("Check headings",self.body("chief"))
        self.command("pause")
        self.assertIn("paused",self.cli(self.chief,"watch"))
        self.assertIn("guide.md",self.studio.room.brief())
        with patch("studio.tm", return_value="Trust this folder?\n ❯ No, exit\n   Yes, I trust this folder") as tm:
            with self.assertRaisesRegex(ValueError,"menu"): self.command("brief")
            self.assertEqual(tm.call_count,1)
        with patch("studio.tm",return_value="") as tm:
            self.command("brief")
            self.assertIn("paste-buffer",[c.args[0] for c in tm.call_args_list])
            self.assertNotIn("send-keys",[c.args[0] for c in tm.call_args_list])
