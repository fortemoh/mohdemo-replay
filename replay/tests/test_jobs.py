"""Parts, numbers, names and what's kept: nothing here runs anything."""

import csv
import json
import os
import sys
import unittest

from replay import store
from replay.jobs import (
    Clip, Frag, Job, Part, Status, clip_rows, file_name, free_path, make_jobs, split, write_clip_list,
)
from replay.settings import Encoding, Look, RecordChoices, load_settings, config_path, parse_size
from replay.text import about, either, parse_clock
from replay.tool import Filter
from replay.widgets import names_in, quoted

from .support import Case

MINUTE = 60_000


def clips(*lengths: int, demo: str = "/demos/a.dm3") -> list[Clip]:
    """Clips of so many minutes each, a minute apart, with a frag in the middle."""
    made, at = [], 0
    for length in lengths:
        end = at + length * MINUTE
        made.append(Clip(demo, at, end, frags=[Frag((at + end) // 2, "pstn", "Bob", "sniper")]))
        at = end + MINUTE
    return made


def lengths(parts: list[list[Clip]]) -> list[int]:
    return [sum(clip.length for clip in part) // MINUTE for part in parts]


class Splitting(unittest.TestCase):
    def test_cuts_between_clips(self):
        parts = split(clips(4, 4, 4, 4, 4), 10 * MINUTE)
        self.assertEqual([[clip.length // MINUTE for clip in part] for part in parts], [[4, 4], [4, 4, 4]])

    def test_short_rest_joins_the_part_before(self):
        self.assertEqual(lengths(split(clips(494), 60 * MINUTE)), [60] * 7 + [74])
        self.assertEqual(lengths(split(clips(100), 60 * MINUTE)), [60, 40])

    def test_long_clip_goes_on_in_the_next_part(self):
        (first,), (second, third) = split(clips(25, 5), 20 * MINUTE)
        self.assertEqual((first.end, second.start, second.continued, third.continued),
                         (20 * MINUTE, 20 * MINUTE, True, False))
        self.assertEqual((len(first.frags), len(second.frags)), (1, 0))

    def test_nothing_is_lost(self):
        given = clips(3, 50, 7, 1, 1, 90, 2)
        parts = split(given, 20 * MINUTE)
        self.assertEqual(sum(lengths(parts)), 154)
        self.assertEqual(sum(len(clip.frags) for part in parts for clip in part), len(given))


class Making(Case):
    def make(self, given: list[Clip], **choices) -> list[Job]:
        return make_jobs("a demo", given, RecordChoices(folder="/videos", **choices), Look(), Encoding(), "a", "pstn")

    def test_numbers_and_the_list_agree_over_parts(self):
        jobs = self.make(clips(15, 25, 5), split=True, split_minutes=20, numbers=True)
        self.assertEqual([[clip.number for clip in job.clips] for job in jobs], [[1], [2], [2, 3]])
        self.assertEqual([[clip.line(Look()).split()[-1] for clip in job.clips] for job in jobs],
                         [["1"], ["2"], ["2", "3"]])
        for job in jobs:
            job.parts = [Part("part1.mp4", sum(clip.length for clip in job.clips) * 60 // 1000)]
        self.assertEqual([[row[0] for row in clip_rows(job)] for job in jobs], [[1], [2], [2, 3]])
        self.assertEqual([os.path.basename(job.output) for job in jobs], [f"a 0-00 part {i}.mp4" for i in (1, 2, 3)])
        self.assertEqual(jobs[1].label, "a demo (part 2 of 3)")

    def test_no_numbers_unless_asked(self):
        job, = self.make(clips(1, 1))
        self.assertEqual([clip.number for clip in job.clips], [0, 0])

    def test_jobs_share_nothing(self):
        given = clips(1)
        self.make(given, numbers=True)
        self.assertEqual(given[0].number, 0)

    def test_list_leaves_out_what_the_video_has_not(self):
        job, = self.make(clips(1, 2, 3), numbers=True)
        job.clips[1].skipped = "no map"
        job.clips[2].frags = []
        job.video = self.path("video.mp4")
        job.parts = [Part("part1.mp4", 3600), Part("part2.mp4", 3 * 3600 - 600)]
        write_clip_list(job)
        with open(self.path("video.csv"), encoding="utf-8", newline="") as file:
            rows = list(csv.reader(file))
        self.assertEqual(rows, [["Clip", "Video", "Demo", "Time", "Fragger", "Victim", "Weapon"],
                                ["1", "0:00", "a", "0:30", "pstn", "Bob", "Sniper"],
                                ["3", "0:57", "a", "5:00", "", "", ""]])

    def test_camera_of_a_player_not_shown(self):
        look = Look(unshown_camera="eyes")
        self.assertEqual(Clip("a", 10, 20, "behind", 7, number=2).line(look), "10 20 eyes 7 2")
        self.assertEqual(Clip("a", 10, 20).line(look, 15), "15 20 recorded -1 0")

    def test_file_names(self):
        self.assertEqual(file_name("{demo} {start} {player}", "obj", 65_000, "a/b"), "obj 1-05 ab")
        self.assertEqual(file_name("{unknown} {", "obj", 0, ""), "{unknown} {")
        self.assertEqual(file_name("../..", "obj", 0, ""), "video")
        self.assertRegex(file_name("{date}", "obj", 0, ""), r"^\d{4}-\d\d-\d\d \d\d-\d\d$")
        self.assertLessEqual(len(file_name("{player}", "obj", 0, "ü" * 300).encode()), 200)

    def test_never_over_another_video(self):
        for name in ("a.mp4", "a (2).mp4"):
            open(self.path(name), "w").close()
        self.assertEqual(free_path(self.path("a.mp4")), self.path("a (3).mp4"))


class Keeping(Case):
    def test_jobs_come_back_as_they_were(self):
        job = Job("label", "/v/a.mp4", clips(1, 2), Look(force_models=False), Encoding(), Status.PAUSED, folder="/v/.p",
                  parts=[Part("part1.mp4", 60)], tries=3, done=1, resume_at=99)
        job.clips[0].demo = "/demos/été.dm3" if sys.platform == "win32" else os.fsdecode(b"/demos/\xe9t\xe9.dm3")
        store.save(self.path("queue.json"), [job])
        back, = store.read(list[Job], self.path("queue.json"), [])
        self.assertEqual(vars(back), vars(job))
        self.assertIs(back.status, Status.PAUSED)

    def test_a_bad_file_is_set_aside(self):
        good = {"label": "a", "output": "b", "clips": [], "look": {}, "encoding": {}}
        for bad in ("{", "[1]", '{"a": 1}', "\xff", *(json.dumps([good | wrong]) for wrong in (
                {"clips": 5}, {"output": None}, {"status": "?"}, {"clips": [{}]}, {"done": "1"}))):
            with self.subTest(bad):
                with open(self.path("queue.json"), "w", encoding="latin-1") as file:
                    file.write(bad)
                self.assertEqual(store.read(list[Job], self.path("queue.json"), []), [])
                self.assertFalse(os.path.exists(self.path("queue.json")))
                with open(self.path("queue.json.bad"), encoding="latin-1") as file:
                    self.assertEqual(file.read(), bad)

    def test_settings(self):
        settings = load_settings()
        settings.look.viewmodel, settings.sources = "none", ["unshown"]
        settings.encoding.stretched = True
        settings.save()
        loaded = load_settings()
        self.assertEqual(loaded, settings)
        self.assertTrue(loaded.encoding.summary().startswith("1440x1080 (4:3 stretched), "))
        with open(config_path("settings.json"), "w", encoding="utf-8") as file:
            json.dump({"rules": "realism", "no longer there": 1,
                       "look": {"viewmodel": True, "censor": True, "censor_words": "old"}}, file)
        migrated = load_settings()
        self.assertEqual((migrated.rules, migrated.look.viewmodel), ("realism", "weapon"))
        with open(config_path("settings.json"), "w", encoding="utf-8") as file:
            json.dump({"look": {"viewmodel": False}}, file)
        self.assertEqual(load_settings().look.viewmodel, "none")


class Words(unittest.TestCase):
    def test_filter_as_the_tool_takes_it(self):
        self.assertEqual(Filter().fields(), [])
        chosen = Filter(searches=["pstn v2", "tommeh"], recorders=["Bob"], rules="realism", short=True,
                        killers=["a,b", "gr*m"], victims=["x"], weapons=["sniper", "mg"],
                        sources=["recorder", "unshown"], great=True, objective=True)
        self.assertEqual(chosen.fields(), [
            "search=pstn v2", "search=tommeh", "recorder=Bob", "killer=a,b", "killer=gr*m", "victim=x",
            "weapon=sniper", "weapon=mg", "from=recorder", "from=unshown", "rules=realism", "level=obj/", "great=1",
            "short=1"])
        self.assertEqual(chosen.words(), "frags by a,b or gr*m of x with sniper or StG / BAR on obj maps from the "
                                         "recorder and unspecced, great ones")

    def test_names_with_commas(self):
        names = ["pstn", "a, b", '"q"', "x"]
        self.assertEqual(names_in(", ".join(map(quoted, names))), names)
        self.assertEqual(names_in(' pstn ,, tommeh,"half'), ["pstn", "tommeh", "half"])
        self.assertEqual(names_in(""), [])

    def test_times_and_sizes(self):
        self.assertEqual([parse_clock(text) for text in ("90", "1:30.5", "1:00:00", "x", "-1", "nan", "")],
                         [90_000, 90_500, 3_600_000, None, None, None, None])
        self.assertEqual([about(minutes * MINUTE) for minutes in (0, 34, 353)],
                         ["under a minute", "about 34 min", "about 5 h 53 min"])
        self.assertEqual([parse_size(text) for text in ("1920x1080", " 640 × 480 ", "0x5", "big")],
                         [(1920, 1080), (640, 480), None, None])
        self.assertEqual([either(words) for words in ([], ["a"], "abc")], ["", "a", "a, b or c"])


if __name__ == "__main__":
    unittest.main()
