import unittest
from types import SimpleNamespace
from unittest.mock import patch

from studio import Studio, menu_options, wrap_terminal


class PromptInput(unittest.TestCase):
    def setUp(self):
        self.studio = Studio(".")
        self.addCleanup(self.studio.pool.shutdown)
        self.studio.selected = "%7"
        self.studio.lanes["%7"] = SimpleNamespace(ident="session7", pane="%7", dead=False)
        self.names = ["No, exit", "Yes, I trust this folder"]
        self.screen = "Trust this folder?\n\n ❯ No, exit\n   Yes, I trust this folder\n\n Enter to confirm"

    def test_menu_click_moves_without_submitting(self):
        with patch("studio.tm", return_value=self.screen) as tm:
            self.studio.command(dict(op="option", target="session7", value=self.names[1], options=self.names))
        self.assertEqual(tm.call_args.args, ("send-keys", "-t", "%7", "Down"))

    def test_stale_menu_or_session_cannot_receive_input(self):
        with patch("studio.tm", return_value="New prompt") as tm:
            with self.assertRaises(ValueError):
                self.studio.command(dict(op="option", target="session7", value=self.names[1], options=self.names))
            self.assertEqual(tm.call_count, 1)
            with self.assertRaises(ValueError):
                self.studio.command(dict(op="key", target="some-other-pane", value="Enter"))
            self.studio.scroll = 3
            with self.assertRaises(ValueError):
                self.studio.command(dict(op="key", target="session7", value="Enter"))
            self.assertEqual(tm.call_count, 1)

    def test_numbered_menu_maps_wrapped_choices(self):
        lines = ["Header", "", "  1. Trust and continue", "› 2. Go back", ""]
        start, active, options = menu_options(lines)
        self.assertEqual((start, active, options), (2, 3, ["1. Trust and continue", "2. Go back"]))
        origins = []
        wrap_terminal([[[line, -1, -1]] for line in lines], 10, origins)
        self.assertEqual(origins.count(start), 3)
        self.assertEqual(menu_options(["❯ normal prompt", "  normal output"])[2], [])


if __name__ == "__main__":
    unittest.main()
