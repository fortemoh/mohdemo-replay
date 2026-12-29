"""The client of the tool, with a fake one."""

import os
import sys
import unittest

from replay.tool import Demo, Filter, Tool

from .support import Case

KILLS = [(20_000, "pstn", "Bob", "sniper", "recorder"), (60_000, "Mako", "a,b", "smg", "unshown"),
         (62_000, "Mako", "Bob", "smg", "followed")]


class ToolTest(Case):
    def setUp(self):
        super().setUp()
        self.tool = Tool()
        self.addCleanup(self.close)
        self.errors: list[str] = []
        self.tool.failed.connect(self.errors.append)

    def close(self) -> None:
        self.tool.close()
        self.wait(lambda: not self.tool.running, self.tool.ended)

    def ask(self, request, *arguments):
        """The answer to a request."""
        answers = []
        request(*arguments, answers.append)
        self.wait(lambda: answers, self.tool._process.readyReadStandardOutput)
        return answers[0]

    def open(self) -> int:
        return self.ask(self.tool.open, self.bin_path("mohdemo"), self.settings.demos)

    def test_lists_plans_and_tells_what_failed(self):
        self.demo("a", kills=KILLS)
        self.demo("in/b", kills=KILLS[:1], rules="realism")
        self.demo("broken", bad="not a demo")
        indexed = []
        self.tool.indexed.connect(lambda *how: indexed.append(how))
        self.assertEqual(self.open(), 3)
        listing = self.ask(self.tool.query, Filter())
        self.assertEqual(indexed, [(3, 3, [{"path": "broken.dm3", "error": "not a demo"}])])
        self.assertEqual([(demo.path, demo.frags) for demo in listing.demos], [("a.dm3", 3), ("in/b.dm3", 1)])
        self.assertEqual([(tally.name, tally.count) for tally in listing.fraggers], [("Mako", 2), ("pstn", 2)])
        clips = self.ask(self.tool.clips, listing.demos, Filter())
        self.assertEqual([(clip.demo, clip.start, clip.view, clip.client, len(clip.frags)) for clip in clips], [
            (self.path("demos", "a.dm3"), 18_000, "recorded", -1, 1),
            (self.path("demos", "a.dm3"), 58_000, "behind", 7, 2),
            (self.path("demos", "in/b.dm3"), 18_000, "recorded", -1, 1)])

    def test_a_name_with_a_comma_is_one_name(self):
        self.demo("a", kills=KILLS)
        self.open()
        listing = self.ask(self.tool.query, Filter(victims=["a,b"]))
        self.assertEqual([(demo.frags, demo.players[0].name) for demo in listing.demos], [(1, "Mako")])

    def test_a_file_name_can_be_any_bytes(self):
        path = self.demo("été 日本語" if sys.platform == "win32" else b"\xe9t\xe9 \xc3\xa9", kills=KILLS)
        self.open()
        listing = self.ask(self.tool.query, Filter())
        clips = self.ask(self.tool.clips, listing.demos, Filter())
        self.assertEqual({clip.demo for clip in clips}, {path})
        self.assertTrue(os.path.isfile(clips[0].demo))

    def test_only_the_last_query_is_answered(self):
        self.demo("a", kills=KILLS)
        self.open()
        answers = []
        self.tool.query(Filter(killers=["pstn"]), lambda listing: answers.append("first"))
        self.tool.query(Filter(), lambda listing: answers.append("last"))
        self.wait(lambda: answers, self.tool._process.readyReadStandardOutput)
        self.assertEqual(answers, ["last"])

    def test_a_demo_that_cant_be_planned_has_no_clips(self):
        self.demo("a", kills=KILLS)
        self.open()
        clips = self.ask(self.tool.clips, [Demo("gone.dm3"), Demo("a.dm3")], Filter())
        self.assertEqual(len(clips), 2)
        self.assertEqual(self.errors, ["gone.dm3 isn't indexed"])

    def test_starts_again_after_it_quit(self):
        self.demo("a", kills=KILLS)
        self.open()
        planned = []
        self.tool.clips([Demo("a.dm3")], Filter(searches=["quit"]), planned.append)
        self.wait(lambda: self.errors, self.tool.failed)
        self.assertEqual((self.errors, planned), (["The demo tool quit: out of memory"], [[]]))
        self.assertEqual(len(self.ask(self.tool.query, Filter()).demos), 1)

    def test_tells_when_it_isnt_there(self):
        self.tool.open(self.path("bin", "nothing"), self.settings.demos, self.fail)
        self.wait(lambda: self.errors, self.tool.failed)
        self.assertIn("The demo tool quit: ", self.errors[0])


if __name__ == "__main__":
    unittest.main()
