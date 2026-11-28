import unittest
from studio import ANSI16, palette, terminal_rows, wrap_terminal


class TerminalColors(unittest.TestCase):
    def test_palette_and_truecolor_survive_reset_and_wrap(self):
        rows = terminal_rows("\033[1;31mA\033[22;38;5;45;48;2;1;2;3m界\033[0mB\n")
        self.assertEqual(wrap_terminal(rows, 3), [
            [["A", ANSI16[9], -1], ["界", palette(45), 0x010203]], [["B", -1, -1]],
        ])

    def test_rgb_is_independent_of_intensity(self):
        self.assertEqual(terminal_rows("\033[1;38;2;128;0;0mA\033[7mB")[0],
                         [["A", 0x800000, -1], ["B", 0x10172a, 0x800000]])

    def test_decoration_and_link_targets_are_not_replayed(self):
        rows = terminal_rows("\033]8;;https://example.org\033\\one\033]8;;\033\\\033[2Ktwo\n")
        self.assertEqual("".join(run[0] for run in rows[0]), "onetwo")

    def test_color_changes_without_text_changes_are_distinct(self):
        self.assertNotEqual(terminal_rows("\033[34mhello"), terminal_rows("\033[35mhello"))


if __name__ == "__main__":
    unittest.main()
