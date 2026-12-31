"""The queue: one video after the other, kept between starts."""

import json
import os
import unittest

from replay.jobs import Clip, Job, Status
from replay.settings import Encoding, Look, config_path
from replay.tool import Filter
from replay.videos import Videos

from .support import Case

DONE, CANCELED, FAILED = Status.DONE, Status.CANCELED, Status.FAILED
PAUSED, WAITING, RECORDING = Status.PAUSED, Status.WAITING, Status.RECORDING


class VideosTest(Case):
    def setUp(self):
        super().setUp()
        self.demo("a")
        self.start()
        self.addCleanup(self.close)

    def start(self) -> None:
        self.videos = Videos(self.settings)
        self.told, self.began = [], []
        self.videos.told.connect(self.told.append)
        self.videos.progress.connect(lambda job, text: job in self.began or self.began.append(job))

    def close(self) -> None:
        self.videos.close()
        self.wait(lambda: not self.videos.running, self.videos.ended)

    def make(self, count: int, length: int = 1000) -> list[Job]:
        return [self.job(Clip(self.path("demos", "a.dm3"), 0, length), name=str(i)) for i in range(count)]

    def rest(self) -> None:
        """Waits until nothing records."""
        self.wait(lambda: not self.videos.running, self.videos.changed)

    def statuses(self) -> list[Status]:
        return [job.status for job in self.videos.jobs]

    def test_one_after_the_other_in_their_order(self):
        jobs = self.make(3)
        jobs[1].clips[0].demo = self.demo("bad", fails="load")
        self.videos.add(jobs)
        self.videos.move([jobs[2]], -1)
        self.rest()
        self.assertEqual(self.began, [jobs[0], jobs[2], jobs[1]])
        self.assertEqual(self.statuses(), [DONE, DONE, FAILED])
        self.assertIn("Couldn't record 1.mp4: bad: Couldn't load maps/dm/custom.bsp", self.told)

    # canceling or pausing several started the next ones one by one, and froze the window

    def test_canceling_or_pausing_several_starts_none_of_them(self):
        self.setenv(FAKE_GAME="still")
        for action, status in ((self.videos.cancel, CANCELED), (self.videos.pause, PAUSED)):
            with self.subTest(status):
                self.began.clear()
                self.videos.jobs.clear()
                jobs = self.make(4, 9000)
                self.videos.add(jobs)
                self.wait(lambda: self.videos._recorder._game.state.frames, self.videos.progress)
                action(jobs)
                self.assertEqual(self.statuses()[1:], [status] * 3)
                self.rest()
                self.assertEqual((self.began, self.statuses()), (jobs[:1], [status] * 4))

    def test_pause_one_and_the_next_begins(self):
        self.setenv(FAKE_GAME="still")
        jobs = self.make(2, 9000)
        self.videos.add(jobs)
        self.wait(lambda: jobs[0] in self.began, self.videos.progress)
        self.videos.pause(jobs[:1])
        os.environ["FAKE_GAME"] = ""
        self.rest()
        self.assertEqual(self.statuses(), [PAUSED, DONE])
        self.videos.resume(jobs)
        self.rest()
        self.assertEqual((self.statuses(), self.video(jobs[0].video)["frames"]), ([DONE, DONE], 540))

    def test_move(self):
        self.settings.exe = ""  # nothing records
        jobs = self.make(4)
        self.videos.add(jobs)
        self.videos.move(jobs[2:], -1)
        self.assertEqual(self.videos.jobs, [jobs[0], jobs[2], jobs[3], jobs[1]])
        self.videos.move([jobs[0]], -1)
        self.videos.move([jobs[1]], 1)
        self.assertEqual(self.videos.jobs, [jobs[0], jobs[2], jobs[3], jobs[1]])

    def test_record_again_and_remove_finished(self):
        jobs = self.make(3)
        jobs[1].clips[0].demo = self.demo("bad", fails="load")
        jobs[2].encoding = type(jobs[2].encoding)(ffmpeg="/gone")
        self.videos.add(jobs)
        self.rest()
        self.videos.record_again(jobs)
        self.rest()
        self.assertEqual(sorted(os.listdir(self.path("videos")))[1:], ["0 (2).mp4", "0.mp4"])
        self.videos.remove_finished()
        self.assertEqual(self.videos.jobs, [jobs[2]])  # its clips are recorded, only joining them failed
        self.videos.cancel(jobs[2:])
        self.videos.remove_finished()
        self.assertEqual((self.videos.jobs, sorted(os.listdir(self.path("videos")))), ([], ["0 (2).mp4", "0.mp4"]))

    def test_goes_on_at_the_next_start(self):
        self.setenv(FAKE_GAME="still")
        jobs = self.make(2, 9000)
        self.videos.add(jobs)
        self.wait(lambda: self.videos._recorder._game.state.frames == 180, self.videos.progress)
        self.close()
        os.environ["FAKE_GAME"] = ""
        self.start()
        self.videos.load()
        self.assertEqual((self.statuses(), self.videos.jobs[0].resume_at), ([RECORDING, WAITING], 3000))
        self.rest()
        self.assertEqual([self.video(job.video)["frames"] for job in self.videos.jobs], [540, 540])

    def test_goes_on_after_the_app_died(self):
        jobs = self.make(1)
        jobs[0].status = RECORDING
        os.makedirs(os.path.dirname(config_path("queue.json")))
        with open(config_path("queue.json"), "w", encoding="utf-8") as file:
            json.dump(jobs, file, default=vars)
        self.videos.load()
        self.rest()
        self.assertEqual(self.statuses(), [DONE])

    # a bad queue.json stopped the app from opening

    def test_a_queue_that_cant_be_read(self):
        os.makedirs(os.path.dirname(config_path("queue.json")))
        with open(config_path("queue.json"), "w", encoding="utf-8") as file:
            file.write('[{"clips": 1}]')
        self.videos.load()
        self.assertEqual(self.videos.jobs, [])
        self.assertIn("queue.json.bad", self.told[0])

    def test_waits_for_the_game_to_be_set(self):
        exe, self.settings.exe = self.settings.exe, ""
        self.videos.add(self.make(1))
        self.assertEqual(self.statuses(), [WAITING])
        self.settings.exe = exe
        self.videos.update()
        self.rest()
        self.assertEqual(self.statuses(), [DONE])

    def test_edit_reloads_and_updates_job(self):
        self.setenv(FAKE_GAME="still")
        job, = self.make(1, 9000)
        self.videos.add([job])
        self.wait(lambda: self.videos._recorder._game.state.frames == 180, self.videos.progress)
        self.videos.pause([job])
        self.rest()
        self.assertEqual((job.status, len(job.parts)), (PAUSED, 1))

        # changing only the output path keeps already-recorded parts
        renamed = self.path("videos", "renamed.mp4")
        self.videos.edit(job, renamed, job.look, job.encoding, numbers=False, record=False)
        self.assertEqual((job.status, job.output, len(job.parts)), (PAUSED, renamed, 1))

        # changing look, encoding or numbering discards stale parts and stays paused on Save
        new_look = Look(unshown_camera="eyes", viewmodel="none")
        new_enc = Encoding(size="1280x720", fps=60, blur=True, crf=22, ffmpeg=job.encoding.ffmpeg)
        self.videos.edit(job, renamed, new_look, new_enc, numbers=True, record=False)
        self.assertEqual((job.status, job.look, job.encoding, job.parts, job.clips[0].number),
                         (PAUSED, new_look, new_enc, [], 1))

        # Save & Record queues and records with the modified settings
        os.environ["FAKE_GAME"] = ""
        self.videos.edit(job, renamed, new_look, new_enc, numbers=True, record=True)
        self.rest()
        self.assertEqual((job.status, job.video), (DONE, renamed))
        self.assertEqual(self.video(job.video)["played"][0][5], 1)

        # editing a finished job with Save resets it to paused without auto-starting
        self.videos.edit(job, self.path("videos", "v2.mp4"), Look(), new_enc, numbers=False, record=False)
        self.assertEqual((job.status, job.video, job.clips[0].number), (PAUSED, "", 0))

    def test_edit_clips_and_filter_roundtrip(self):
        chosen = Filter(searches=["bridge", "a, b"], recorders=["pstn"], rules="default", short=True,
                        killers=["mrcl", "youssef"], victims=["Bob"], weapons=["sniper", "smg"],
                        sources=["recorder", "followed", "unshown"], great=True, objective=True)
        self.assertEqual(Filter.from_fields(chosen.fields()), chosen)

        self.setenv(FAKE_GAME="still")
        demo = self.path("demos", "a.dm3")
        job = self.job(Clip(demo, 0, 9000), Clip(demo, 10_000, 12_000), name="multi")
        self.videos.add([job])
        self.wait(lambda: self.videos._recorder._game.state.frames == 180, self.videos.progress)
        self.videos.pause([job])
        self.rest()
        self.assertEqual((job.status, len(job.parts)), (PAUSED, 1))

        # passing the same clips keeps already-recorded parts; passing empty clips is ignored
        self.videos.edit(job, job.output, job.look, job.encoding, numbers=False, record=False, clips=list(job.clips))
        self.assertEqual((len(job.clips), len(job.parts)), (2, 1))
        self.videos.edit(job, job.output, job.look, job.encoding, numbers=False, record=False, clips=[])
        self.assertEqual(len(job.clips), 2)

        # dropping clip 0 discards stale parts, renumbers remaining clip, and records only clip 1
        os.environ["FAKE_GAME"] = ""
        self.videos.edit(job, job.output, job.look, job.encoding, numbers=True, record=True, clips=[job.clips[1]])
        self.rest()
        self.assertEqual((job.status, len(job.clips), job.clips[0].number), (DONE, 1, 1))
        self.assertEqual([piece[1:3] for piece in self.video(job.video)["played"]], [[10_000, 12_000]])


if __name__ == "__main__":
    unittest.main()
