"""Recording a job: what's kept, left out, joined and told, whatever goes wrong."""

import os
import shutil
import subprocess
import sys
import time
import unittest

from replay.jobs import Clip, Frag, Job, Status
from replay.recorder import Recorder

from .support import Case


class RecorderTest(Case):
    def record(self, job: Job, during=None) -> list[str]:
        """Records job, during(recorder) being called each time it tells how far it is;
        returns what it told."""
        told = []
        recorder = self.recorder = Recorder(job, self.settings.exe, self.settings.game)
        recorder.progress.connect(told.append)
        if during:
            recorder.progress.connect(lambda text: during(recorder))
        recorder.start()
        self.wait(lambda: job.status != Status.RECORDING, recorder.finished)
        return told

    def played(self, job: Job) -> list[tuple]:
        """What's in the video: (demo, from, to), stretches cut in parts put together."""
        found = []
        for demo, start, end, *_ in self.video(job.video)["played"]:
            name = os.path.basename(demo)[:-4]
            if found and found[-1][0] == name and found[-1][2] == start:
                found[-1] = (name, found[-1][1], end)
            else:
                found.append((name, start, end))
        return found

    def kept(self, job: Job) -> list[str]:
        return sorted(file for file in os.listdir(job.folder) if file.startswith("part") and file.endswith(".mp4"))

    def starts(self) -> int:
        """How many games it took."""
        return self.commands().count("demo d1")

    def test_one_game_for_all_the_demos(self):
        a, b = self.demo("a"), self.demo("b")
        job = self.job(Clip(a, 1000, 61_000), Clip(a, 90_000, 90_500), Clip(b, 0, 2000, "behind", 7, number=3))
        told = self.record(job)
        self.assertEqual((job.status, job.error, job.video), (Status.DONE, "", self.path("videos", "video.mp4")))
        self.assertEqual(self.played(job), [("a", 1000, 61_000), ("a", 90_000, 90_500), ("b", 0, 2000)])
        self.assertEqual(self.video(job.video)["played"][-1][3:], ["behind", 7, 3])
        self.assertEqual(self.starts(), 1)
        self.assertEqual(os.listdir(self.path("videos")), ["video.mp4"])
        self.assertTrue(any(text.startswith("Recording ") for text in told))
        self.assertIn("Joining 2 parts: 99%", told)

    def test_never_over_a_video_there(self):
        os.makedirs(self.path("videos"))
        with open(self.path("videos", "video.mp4"), "w") as file:
            file.write("mine")
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        self.assertEqual(job.video, self.path("videos", "video (2).mp4"))

    def test_the_list_of_clips(self):
        job = self.job(Clip(self.demo("a"), 0, 1000, number=1, frags=[Frag(500, "pstn", "Bob", "smg")]))
        self.record(job)
        with open(self.path("videos", "video.csv"), encoding="utf-8") as file:
            self.assertEqual(file.read().splitlines()[1], "1,0:00,a,0:00,pstn,Bob,SMG")

    # the old app deleted all the clips made at any last error

    def test_clips_survive_a_join_that_fails_and_only_that_is_done_again(self):
        job = self.job(Clip(self.demo("a"), 0, 1000), Clip(self.demo("b"), 0, 4000))
        for how, why in (("fails", "No space left on device"), ("short", "FFmpeg only joined 1 of 5 seconds")):
            with self.subTest(how):
                self.setenv(FAKE_JOIN=how)
                self.record(job)
                self.assertEqual(job.status, Status.FAILED)
                self.assertIn(why, job.error)
                self.assertEqual(self.kept(job), ["part1.mp4", "part2.mp4"])
        os.environ["FAKE_JOIN"] = ""
        commands = self.commands()
        self.record(job)
        self.assertEqual((job.status, self.played(job)), (Status.DONE, [("a", 0, 1000), ("b", 0, 4000)]))
        self.assertEqual(self.commands(), commands)

    def test_a_game_that_cant_start(self):
        self.settings.exe = self.path("bin", "gone")
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        self.assertEqual((job.status, job.tries), (Status.FAILED, 1))
        self.assertIn("Couldn't start", job.error)

    def test_clips_survive_ffmpeg_missing(self):
        job = self.job(Clip(self.demo("a"), 0, 1000))
        job.encoding.ffmpeg = self.path("bin", "gone")
        self.record(job)
        self.assertEqual((job.status, self.kept(job)), (Status.FAILED, ["part1.mp4"]))
        self.assertIn("couldn't start", job.error)

    @unittest.skipIf(sys.platform == "win32", "POSIX directory permissions")
    def test_clips_survive_a_move_that_fails(self):
        job = self.job(Clip(self.demo("a"), 0, 1000))

        def lock(recorder: Recorder) -> None:
            if recorder._joiner:
                os.chmod(self.path("videos"), 0o500)
        self.addCleanup(os.chmod, self.path("videos"), 0o700)
        os.makedirs(self.path("videos"))
        self.record(job, lock)
        self.assertEqual((job.status, "part1.mp4" in self.kept(job)), (Status.FAILED, True))
        self.assertIn("Permission denied", job.error)
        os.chmod(self.path("videos"), 0o700)
        self.record(job)
        self.assertEqual((job.status, self.starts()), (Status.DONE, 1))

    # it recorded into /tmp when it couldn't write in the folder chosen

    @unittest.skipIf(sys.platform == "win32", "POSIX directory permissions")
    def test_a_folder_that_cant_be_written_is_told_at_once(self):
        os.makedirs(self.path("videos"))
        os.chmod(self.path("videos"), 0o500)
        self.addCleanup(os.chmod, self.path("videos"), 0o700)
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        self.assertEqual((job.status, job.error),
                         (Status.FAILED, f"Can't write in {self.path('videos')}: Permission denied"))
        self.assertEqual((os.listdir(self.path("tmp")), self.commands()), ([], []))

    def test_an_unwritable_output_folder_is_told_at_once(self):
        with open(self.path("videos"), "w", encoding="utf-8") as file:
            file.write("not a folder")
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        self.assertEqual(job.status, Status.FAILED)
        self.assertTrue(job.error.startswith(f"Can't write in {self.path('videos')}: "))
        self.assertEqual((os.listdir(self.path("tmp")), self.commands()), ([], []))

    # it hid why the only clip of a video failed

    def test_why_a_single_clip_failed(self):
        job = self.job(Clip(self.demo("a", fails="load"), 0, 1000))
        self.record(job)
        self.assertEqual((job.status, job.error), (Status.FAILED, "a: Couldn't load maps/dm/custom.bsp"))
        self.assertEqual(os.listdir(self.path("videos")), [])

    def test_a_clip_that_fails_is_left_out(self):
        a, b, c = self.demo("a"), self.demo("b", fails="load"), self.demo("c")
        job = self.job(Clip(a, 0, 1000), Clip(b, 0, 1000), Clip(c, 0, 1000))
        self.record(job)
        self.assertEqual((job.status, self.played(job)), (Status.DONE, [("a", 0, 1000), ("c", 0, 1000)]))
        self.assertEqual([clip.skipped for clip in job.clips], ["", "b: Couldn't load maps/dm/custom.bsp", ""])
        self.assertEqual(self.starts(), 1)

    def test_a_crash_costs_only_its_clip(self):
        a = self.demo("a", fails="crash", at=20_000)
        job = self.job(Clip(a, 0, 1000), Clip(a, 10_000, 11_000), Clip(a, 20_000, 21_000),
                       Clip(self.demo("b"), 0, 1000))
        self.record(job)
        self.assertEqual(job.status, Status.DONE)
        self.assertEqual(self.played(job), [("a", 0, 1000), ("a", 10_000, 11_000), ("b", 0, 1000)])
        self.assertIn("The game crashed", job.clips[2].skipped)
        self.assertEqual(self.starts(), 3)

    def test_a_crash_that_doesnt_come_back_costs_nothing(self):
        job = self.job(*(Clip(self.demo("a", fails="crash", at=5000, times=1), start, start + 2000)
                         for start in (0, 4000, 8000)))
        self.record(job)
        self.assertEqual((job.status, job.left_out), (Status.DONE, []))
        self.assertEqual(self.played(job), [("a", 0, 2000), ("a", 4000, 6000), ("a", 8000, 10_000)])

    def test_three_failures_in_a_row_stop_it_and_resume_goes_on(self):
        good = self.demo("good")
        bad = [self.demo(name, fails="ffmpeg", times=2) for name in "bcd"]
        job = self.job(Clip(good, 0, 1000), *(Clip(demo, 0, 1000) for demo in bad), Clip(good, 5000, 6000))
        self.record(job)
        self.assertEqual((job.status, job.done, self.kept(job)), (Status.FAILED, 1, ["part1.mp4"]))
        self.assertIn("3 clips in a row weren't recorded. d: Couldn't write the video: No space left", job.error)
        self.record(job)
        self.assertEqual((job.status, job.left_out, len(self.played(job))), (Status.DONE, [], 5))

    def test_resume_gets_past_demos_that_never_play(self):
        good = self.demo("good")
        job = self.job(*(Clip(self.demo(name, fails="load"), 0, 1000) for name in "abc"), Clip(good, 0, 1000))
        self.record(job)
        self.assertEqual(job.status, Status.FAILED)
        self.record(job)
        self.assertEqual((job.status, len(job.left_out), self.played(job)), (Status.DONE, 3, [("good", 0, 1000)]))

    # it waited forever for a game that hung

    def test_a_game_that_hangs(self):
        job = self.job(Clip(self.demo("a", fails="hang", at=1000, times=1), 0, 4000))
        self.addCleanup(setattr, Recorder, "STALL", Recorder.STALL)
        Recorder.STALL = 300
        self.record(job)
        self.assertEqual((job.status, self.played(job), self.starts()), (Status.DONE, [("a", 0, 4000)], 2))

    def test_a_game_that_waits_for_ffmpeg_isnt_hung(self):
        job = self.job(Clip(self.demo("a", fails="hang", at=1000, times=1), 0, 4000))
        self.addCleanup(setattr, Recorder, "STALL", Recorder.STALL)
        Recorder.STALL = 50
        looks = []

        def write(recorder: Recorder) -> None:
            """Something newer each time the recorder looks, for a while."""
            if not looks:
                recorder._watchdog.timeout.connect(lambda: looks.append(len(looks)))
            path = os.path.join(job.folder, "part1.mp4.part.mp4")
            open(path, "w").close()
            soon = time.time() + 0.2
            os.utime(path, (soon, soon))
        self.record(job, write)
        self.assertGreater(len(looks), 3)
        self.assertEqual(job.status, Status.DONE)

    def test_a_game_that_doesnt_start(self):
        self.setenv(FAKE_GAME="broken")
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        self.assertEqual((job.status, job.error), (Status.FAILED, "The game quit with exit code 3"))

    def test_pause_goes_on_from_the_frame(self):
        self.setenv(FAKE_GAME="still")
        a = self.demo("a")
        job = self.job(Clip(a, 0, 1000), Clip(a, 5000, 15_000), Clip(self.demo("b"), 0, 1000))
        self.record(job, lambda recorder: recorder._game and recorder._game.state.frames == 180 and recorder.pause())
        self.assertEqual((job.status, job.done, job.resume_at, len(job.parts)), (Status.PAUSED, 1, 7000, 1))
        os.environ["FAKE_GAME"] = ""
        self.record(job)
        self.assertEqual(self.played(job), [("a", 0, 1000), ("a", 5000, 15_000), ("b", 0, 1000)])
        self.assertEqual(self.video(job.video)["frames"], 12 * 60)

    def test_pause_before_the_first_frame_and_while_joining(self):
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job, Recorder.pause)
        self.assertEqual((job.status, job.done, job.parts), (Status.PAUSED, 0, []))
        self.setenv(FAKE_JOIN="hangs")
        self.record(job, lambda recorder: recorder._joined_seconds and recorder.pause())
        self.assertEqual((job.status, job.done, len(self.kept(job))), (Status.PAUSED, 1, 1))
        os.environ["FAKE_JOIN"] = ""
        self.record(job)
        self.assertEqual((job.status, self.starts()), (Status.DONE, 1))

    def test_pause_of_a_game_that_hangs(self):
        job = self.job(Clip(self.demo("a", fails="hang", at=1000), 0, 4000))
        self.addCleanup(setattr, Recorder, "CUT_WAIT", Recorder.CUT_WAIT)
        Recorder.CUT_WAIT = 50
        self.record(job, lambda recorder: recorder._game and recorder._game.state.frames and recorder.pause())
        self.assertEqual((job.status, job.done), (Status.PAUSED, 0))

    def test_cancel_leaves_nothing(self):
        self.setenv(FAKE_GAME="still")
        job = self.job(Clip(self.demo("a"), 0, 1000), Clip(self.demo("b"), 0, 9000))
        self.record(job, lambda recorder: job.parts and recorder.cancel())
        self.assertEqual((job.status, job.parts, os.listdir(self.path("videos"))), (Status.CANCELED, [], []))

    def test_starts_over_when_its_clips_are_gone(self):
        self.setenv(FAKE_JOIN="fails")
        job = self.job(Clip(self.demo("a"), 0, 1000))
        self.record(job)
        shutil.rmtree(job.folder)
        os.environ["FAKE_JOIN"] = ""
        self.record(job)
        self.assertEqual((job.status, self.starts()), (Status.DONE, 2))

    @unittest.skipUnless(shutil.which("ffmpeg"), "needs FFmpeg")
    def test_real_ffmpeg_joins(self):
        """And a part it can't read isn't taken for a success, though it calls it one."""
        job = self.job(Clip(self.demo("a"), 0, 1000), Clip(self.demo("b"), 0, 3000))
        job.encoding.ffmpeg = self.path("bin", "gone")
        self.record(job)
        for part, seconds in zip(job.parts, (1, 3)):
            subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc=s=64x36:r=60",
                            "-f", "lavfi", "-i", "sine", "-t", str(seconds), "-c:v", "libx264", "-c:a", "aac",
                            os.path.join(job.folder, part.file)], check=True)
        job.encoding.ffmpeg = shutil.which("ffmpeg")
        broken = os.path.join(job.folder, job.parts[1].file)
        os.rename(broken, broken + ".whole")
        shutil.copyfile(broken + ".whole", broken)
        os.truncate(broken, os.path.getsize(broken) // 2)
        self.record(job)
        self.assertEqual(job.status, Status.FAILED)
        self.assertIn("FFmpeg only joined 1 of 4 seconds", job.error)
        os.replace(broken + ".whole", broken)
        self.record(job)
        self.assertEqual((job.status, job.error), (Status.DONE, ""))


if __name__ == "__main__":
    unittest.main()
