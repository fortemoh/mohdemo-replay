"""The window, from the lists to the videos, with everything it runs faked."""

import os
import signal
import subprocess
import sys
import time
import unittest
import zipfile

from PySide6.QtCore import Qt
from PySide6.QtWidgets import QMessageBox

from replay.demolist import DATE, PLAYER, DemoList
from replay.gamefiles import player_skins, team_skins
from replay.jobs import Clip, Status
from replay.record_dialog import RecordDialog
from replay.settings import Look, load_settings
from replay.settings_dialog import SettingsDialog
from replay.tool import Demo, Filter
from replay.window import Window

from .support import Case, app

KILLS = [(20_000, "pstn", "Bob", "sniper", "recorder"), (60_000, "Mako", "a, b", "smg", "unshown"),
         (90_000, "Mako", "Bob", "smg", "followed")]


class WindowTest(Case):
    def setUp(self):
        super().setUp()
        self.demo("a", kills=KILLS)
        self.demo("in/b", kills=KILLS[:1], rules="realism", levels=["obj/obj_team4"], recorder="Bob")
        self.demo("in/short", 60_000, kills=KILLS[:1])
        for date, name in enumerate(("in/short", "in/b", "a"), 1_000_000):
            os.utime(self.path("demos", name + ".dm3"), (date, date))

    def open(self) -> Window:
        window = self.window = Window(self.settings)
        self.addCleanup(self.close)
        window.filters._timer.setInterval(0)
        window.start()
        self.wait(lambda: self.names(), window.tool._process.readyReadStandardOutput)
        return window

    def close(self) -> None:
        if self.window._closing:
            return
        ended = []
        self.window.closed.connect(lambda: ended.append(True))
        self.window.close()
        self.wait(lambda: ended, self.window.closed)

    def names(self) -> list[str]:
        """The demos listed, as they're listed."""
        def under(item) -> list[str]:
            inside = [name for i in range(item.childCount()) for name in under(item.child(i))]
            return inside or ([item.text(0)] if item.data(0, Qt.ItemDataRole.UserRole) else [])
        return under(self.window.demos.invisibleRootItem())

    def lists(self, *names: str) -> None:
        self.wait(lambda: self.names() == list(names), self.window.tool._process.readyReadStandardOutput)

    def dialog(self, kind):
        return next(widget for widget in app.topLevelWidgets() if isinstance(widget, kind) and widget.isVisible())

    def done(self) -> None:
        videos = self.window.videos
        self.wait(lambda: videos.jobs and not videos.running, videos.changed)

    def test_filters(self):
        filters = self.open().filters
        self.assertEqual(self.names(), ["b", "a"])  # folders first
        self.assertEqual(self.window.demos.topLevelItem(0).text(0), "in (1)")
        filters.short.setChecked(True)
        self.lists("b", "short", "a")
        filters.short.setChecked(False)
        filters.killer.setText("mako")
        self.lists("a")
        self.assertEqual(self.window.demos.topLevelItem(0).text(PLAYER), "Mako (2)")
        self.assertEqual(self.window.counted.text(), "1 of 3 demos listed, 2 frags, under a minute")
        filters.killer.clear()
        filters.objective.setChecked(True)
        self.lists("b")
        filters.objective.setChecked(False)
        filters.rules.setCurrentText("Default")
        self.lists("a")
        filters.rules.setCurrentText("All")
        filters.search.setText('nobody, "obj_team4 pstn"')
        self.lists("b")
        filters.search.clear()
        filters.weapons["smg"].setChecked(True)
        self.assertEqual(filters.weapon.text(), "SMG")
        self.lists("a")
        filters.weapons["smg"].setChecked(False)
        filters.sources["unshown"].setChecked(True)
        self.wait(lambda: load_settings().sources == ["unshown"], filters.changed)
        self.lists("a")

    def test_menus_of_names(self):
        victim = self.open().filters.victim
        names = victim.names_list()
        self.assertEqual([names.item(i).text() for i in range(names.count())], ["Bob (3)", "a, b (1)"])
        names.itemClicked.emit(names.item(1))
        self.assertEqual((victim.text(), victim.names()), ('"a, b"', ["a, b"]))
        self.lists("a")
        names.itemClicked.emit(names.item(1))
        self.assertEqual(victim.text(), "")

    def test_a_demo_added_is_listed(self):
        self.open()
        self.window._rescanner.setInterval(0)
        self.demo("c", kills=KILLS)
        self.wait(lambda: sorted(self.names()) == ["a", "b", "c"], self.window._watcher.directoryChanged,
                  self.window.tool._process.readyReadStandardOutput)

    def test_watches_with_the_keys_on_the_frags_chosen(self):
        window = self.open()
        item = window.demos.topLevelItem(1)
        window.demos.itemActivated.emit(item, 0)
        poll = window.tool._process.readyReadStandardOutput
        self.wait(lambda: window.player._game, poll)
        game = window.player._game
        self.wait(lambda: "democlips d1.clips all" in self.commands(), game.advanced)
        clips = os.path.join(game._main, "d1.clips")
        self.assertEqual(self.read(clips), ["18000 22000 recorded -1 0", "58000 62000 behind 7 0",
                                            "88000 92000 recorded -1 0"])
        window.filters.killer.setText("pstn")
        self.wait(lambda: len(self.read(clips)) == 1, poll)
        window.demos.itemActivated.emit(window.demos.topLevelItem(0).child(0), 0)
        self.wait(lambda: "demo d2" in self.commands(), poll, game.advanced)  # the same game

    def read(self, path: str) -> list[str]:
        with open(path, encoding="ascii") as file:
            return file.read().splitlines()

    def test_records_the_frags_chosen(self):
        window = self.open()
        window.filters.killer.setText("pstn")
        self.lists("b", "a")
        self.wait(lambda: window._listing.demos[0].frags == 1, window.tool._process.readyReadStandardOutput)
        self.assertEqual(window.record.text(), "Record 2 demos…")
        window.record.click()
        dialog = self.dialog(RecordDialog)
        self.assertEqual(list(dialog.what), ["frags", "everything"])
        self.assertEqual(dialog.what["frags"].text(), "The 2 frags listed, in 2 demos, under a minute")
        dialog.numbers.setChecked(True)
        dialog.pattern.setText("{player} {demo}")
        dialog.unshown_camera.setCurrentIndex(1)
        self.assertEqual(dialog.viewmodel.current(), "full")
        dialog.viewmodel.buttons["none"].click()
        self.assertEqual(dialog.viewmodel.current(), "none")
        dialog.accept()
        self.done()
        job, = window.videos.jobs
        self.assertEqual((job.status, job.label), (Status.DONE, "2 demos, frags by pstn"))
        self.assertEqual((job.demos_folder, Filter.from_fields(job.filters)),
                         (self.settings.demos, Filter(killers=["pstn"])))
        self.assertEqual([os.path.basename(clip.demo) for clip in job.clips], ["b.dm3", "a.dm3"])  # as listed
        self.assertEqual(job.video, self.path("videos", "pstn 2 demos.mp4"))
        self.assertEqual([piece[1:] for piece in self.video(job.video)["played"]],
                         [[18_000, 22_000, "recorded", -1, 1], [18_000, 22_000, "recorded", -1, 2]])
        rows = self.read(self.path("videos", "pstn 2 demos.csv"))[1:]
        self.assertEqual([row.split(",")[0] for row in rows], ["1", "2"])
        kept = load_settings()
        self.assertEqual((kept.record.pattern, kept.look.unshown_camera, kept.look.viewmodel),
                         ("{player} {demo}", "eyes", "none"))

    def test_records_a_stretch_of_the_demo_selected(self):
        window = self.open()
        window.demos.topLevelItem(1).setSelected(True)
        self.assertEqual(window.counted.text(), "1 of the 2 demos selected, 3 frags, under a minute")
        window.record.click()
        dialog = self.dialog(RecordDialog)
        dialog.start.textEdited.emit("")
        dialog.start.setText("1:00")
        dialog.end.setText("1:05")
        dialog.accept()
        self.done()
        job, = window.videos.jobs
        self.assertEqual((job.label, os.path.basename(job.video)), ("a, 1:00 to 1:05", "a 1-00.mp4"))
        self.assertEqual(self.video(job.video)["frames"], 300)

    def test_a_video_each_for_those_in_a_folder(self):
        window = self.open()
        window.filters.short.setChecked(True)
        self.wait(lambda: len(self.names()) == 3, window.tool._process.readyReadStandardOutput)
        window.demos.topLevelItem(0).setSelected(True)
        window.record.click()
        dialog = self.dialog(RecordDialog)
        dialog.what["everything"].setChecked(True)
        dialog.join.setChecked(False)
        dialog.accept()
        self.done()
        self.assertEqual(sorted(os.listdir(self.path("videos"))), ["b 0-00.mp4", "short 0-00.mp4"])

    def test_plays_live(self):
        window = self.open()
        window.record.click()
        dialog = self.dialog(RecordDialog)
        dialog._accept_live()
        self.wait(lambda: window.message.text() == "Played 4 clips live", window.player.told,
                  window.tool._process.readyReadStandardOutput)
        self.assertEqual([command for command in self.commands() if "demoack" not in command],
                         ["demo d1", "demoevents d1.events", "democlips d1.clips",
                          "demo d2", "demoevents d2.events", "democlips d2.clips"])
        self.assertFalse(os.path.exists(self.path("videos")))
        # looking otherwise takes another game
        window.settings.look = Look(viewmodel="none")
        before = window.player._game
        window.demos.itemActivated.emit(window.demos.topLevelItem(1), 0)
        self.wait(lambda: window.player._game not in (None, before), window.tool._process.readyReadStandardOutput,
                  before.exited)

    def test_range_that_isnt_one(self):
        window = self.open()
        window.demos.topLevelItem(1).setSelected(True)
        window.record.click()
        dialog = self.dialog(RecordDialog)
        dialog.what["range"].setChecked(True)
        dialog.end.setText("0:00")
        warned = []
        self.addCleanup(setattr, QMessageBox, "warning", QMessageBox.warning)
        QMessageBox.warning = lambda *what: warned.append(what[2])
        dialog.accept()
        self.assertEqual((warned, window.videos.jobs), (["The start and end times aren't right."], []))
        dialog.reject()

    def test_first_start(self):
        exe, self.settings.exe = self.settings.exe, ""
        window = self.window = Window(self.settings)
        self.addCleanup(self.close)
        window.start()
        dialog = self.dialog(SettingsDialog)
        dialog.exe._edit.setText(exe)
        dialog.fps.setCurrentText("120")
        dialog.stretched.setChecked(True)
        self.assertFalse(dialog.size.isEnabled())
        dialog.accept()
        self.wait(lambda: self.names(), window.tool._process.readyReadStandardOutput)
        kept = load_settings()
        self.assertEqual((kept.exe, kept.encoding.fps, kept.encoding.stretched), (exe, 120, True))

    def test_closing_keeps_what_records_without_waiting(self):
        self.setenv(FAKE_GAME="still")
        window = self.open()
        window.videos.add([self.job(Clip(self.path("demos", "a.dm3"), 0, 9000))])
        self.wait(lambda: window.videos._recorder._game.state.frames, window.videos.progress)
        window.show()
        window.close()
        self.assertFalse(window.isVisible())
        self.wait(lambda: not window.videos.running, window.closed)
        self.assertEqual(window.videos.jobs[0].status, Status.WAITING)
        self.assertEqual(len(window.videos.jobs[0].parts), 1)

    def test_queue_panel(self):
        self.setenv(FAKE_GAME="still")
        window = self.open()
        jobs = [self.job(Clip(self.path("demos", "a.dm3"), 0, 9000), name=str(i)) for i in range(3)]
        window.videos.add(jobs)
        panel = window.queue
        self.wait(lambda: "Recording " in panel._items[jobs[0]].text(2), window.videos.progress)
        self.assertEqual(panel._summary.text(), "1 recording, 2 waiting")
        for job in jobs:
            panel._items[job].setSelected(True)
        self.assertEqual((panel.hold.text(), panel.hold.isEnabled()), ("Pause", True))
        panel.hold.click()
        self.wait(lambda: not window.videos.running, window.videos.changed)
        self.assertEqual((panel._summary.text(), panel.hold.text()), ("3 paused", "Resume"))
        self.assertEqual(panel.picked(), jobs)
        os.environ["FAKE_GAME"] = ""
        panel.hold.click()
        self.wait(lambda: all(job.status == Status.DONE for job in jobs), window.videos.changed)
        self.assertEqual([panel._items[job].text(2) for job in jobs], ["Done"] * 3)

    def test_edits_a_queued_or_done_job(self):
        window = self.open()
        job = self.job(Clip(self.path("demos", "a.dm3"), 0, 2000), name="orig")
        job.status = Status.PAUSED
        window.videos.add([job])
        panel = window.queue
        self.assertFalse(panel.edit.isEnabled())
        panel._items[job].setSelected(True)
        self.assertTrue(panel.edit.isEnabled())

        # Edit look, encoding, output name and clip numbers, then Save (stays paused, global settings unchanged)
        panel.edit.click()
        dialog = self.dialog(RecordDialog)
        self.assertEqual((dialog.windowTitle(), dialog.pattern.text()), ("Edit video", "orig"))
        dialog.unshown_camera.setCurrentIndex(1)
        dialog.viewmodel.buttons["none"].click()
        dialog.numbers.setChecked(True)
        dialog.pattern.setText("edited")
        # Open Video tab via Change… and change resolution for this job only
        change = next(btn for btn in dialog.findChildren(type(panel.edit)) if btn.text() == "Change…")
        change.click()
        s_dialog = self.dialog(SettingsDialog)
        s_dialog.stretched.setChecked(True)
        s_dialog.accept()
        dialog.accept()

        self.assertEqual((job.status, os.path.basename(job.output), job.clips[0].number),
                         (Status.PAUSED, "edited.mp4", 1))
        self.assertEqual((job.look.unshown_camera, job.look.viewmodel, job.encoding.stretched),
                         ("eyes", "none", True))
        self.assertFalse(window.settings.encoding.stretched)

        # Edit again and Save & Record
        panel.edit.click()
        dialog = self.dialog(RecordDialog)
        self.assertEqual((dialog.pattern.text(), dialog.numbers.isChecked()), ("edited", True))
        dialog.record_button.click()
        self.done()
        self.assertEqual((job.status, os.path.basename(job.video)), (Status.DONE, "edited.mp4"))
        self.assertEqual(self.video(job.video)["played"][0][5], 1)

    def test_edits_clips_in_a_job(self):
        window = self.open()
        window.demos.topLevelItem(1).setSelected(True)  # a.dm3 (3 frags: pstn sniper, Mako smg x2)
        window.record.click()
        self.dialog(RecordDialog).accept()
        self.done()
        job, = window.videos.jobs
        self.assertEqual(len(job.clips), 3)

        panel = window.queue
        panel._items[job].setSelected(True)
        panel.edit.click()
        dialog = self.dialog(RecordDialog)
        self.assertEqual(dialog.clips_list.topLevelItemCount(), 3)

        # filter to Mako clips and uncheck only those visible rows
        dialog.clip_filter.setText("mako")
        hidden = [dialog.clips_list.topLevelItem(i).isHidden() for i in range(3)]
        self.assertEqual(hidden, [True, False, False])
        dialog.select_none_clips.click()
        self.assertEqual(len(dialog.selected_clips()), 1)
        self.assertTrue(dialog.save_button.isEnabled())

        # unchecking all clips disables Save, Save & Record, and Play live
        dialog.clip_filter.clear()
        dialog.select_none_clips.click()
        self.assertFalse(dialog.save_button.isEnabled())
        self.assertFalse(dialog.record_button.isEnabled())
        self.assertFalse(dialog.play_live_button.isEnabled())

        # keep clip 0 (pstn) and clip 2 (Mako followed) and Save & Record
        dialog.clips_list.topLevelItem(0).setCheckState(0, Qt.CheckState.Checked)
        dialog.clips_list.topLevelItem(2).setCheckState(0, Qt.CheckState.Checked)
        self.assertIn("2 of 3 clips", dialog._clip_summary.text())
        dialog.record_button.click()
        self.done()
        self.assertEqual((job.status, len(job.clips)), (Status.DONE, 2))
        self.assertEqual([piece[1:3] for piece in self.video(job.video)["played"]],
                         [[18_000, 22_000], [88_000, 92_000]])

    def test_loads_job_filters_and_demo_selection(self):
        window = self.open()
        filters = window.filters
        filters.killer.setText("pstn")
        filters.objective.setChecked(True)
        filters.short.setChecked(True)
        filters.weapons["sniper"].setChecked(True)
        self.lists("b")
        window.record.click()
        self.dialog(RecordDialog).accept()
        self.done()
        obj_job = window.videos.jobs[0]

        # second job: subset of demos (select only in/b while both b and a match killer=pstn)
        filters.objective.setChecked(False)
        filters.short.setChecked(False)
        filters.weapons["sniper"].setChecked(False)
        self.lists("b", "a")
        window.demos.select_paths({"in/b.dm3"})
        window.record.click()
        self.dialog(RecordDialog).accept()
        self.wait(lambda: len(window.videos.jobs) == 2 and not window.videos.running, window.videos.changed)
        subset_job = window.videos.jobs[1]

        # change filters away completely
        filters.killer.setText("mako")
        self.lists("a")

        # 1) Load in filters… from Edit dialog restores full FilterBar state
        panel = window.queue
        panel.list.clearSelection()
        panel._items[obj_job].setSelected(True)
        panel.edit.click()
        dialog = self.dialog(RecordDialog)
        dialog.load_filters_button.click()
        self.lists("b")
        self.assertEqual(filters.filter(), Filter(short=True, killers=["pstn"], weapons=["sniper"], objective=True))
        self.assertEqual([demo.path for demo in window.demos.picked()], ["in/b.dm3"])
        self.assertEqual(window.demos.selectedItems(), [])  # all listed demos matched, so selection stays clear

        # 2) More -> Load filters on subset job from another folder switches folder, restores filter, and selects in/b
        other = self.path("other_demos")
        os.makedirs(other)
        orig_demos = window.settings.demos
        window.settings.demos = other
        window.open_folder()
        self.lists()
        panel.list.clearSelection()
        panel._items[subset_job].setSelected(True)
        panel.load_filters_action.trigger()
        self.lists("b", "a")
        self.wait(lambda: [demo.path for demo in window.demos.picked()] == ["in/b.dm3"],
                  window.demos.itemSelectionChanged)
        self.assertEqual(window.settings.demos, orig_demos)
        self.assertEqual(filters.filter(), Filter(killers=["pstn"]))
        self.assertEqual([demo.path for demo in window.demos.picked()], ["in/b.dm3"])


class Sorting(unittest.TestCase):
    def test_by_what_a_column_means(self):
        demos = DemoList()
        demos.show_demos([Demo("a.dm3", 1, 600_000), Demo("b.dm3", 3, 3_600_000), Demo("z/c.dm3", 2, 1)])
        header = demos.header()

        def order() -> list[str]:
            return [demos.topLevelItem(i).text(0) for i in range(3)]
        self.assertEqual(order(), ["z (1)", "b", "a"])
        header.setSortIndicator(2, Qt.SortOrder.AscendingOrder)
        self.assertEqual(order(), ["z (1)", "a", "b"])
        header.setSortIndicator(DATE, Qt.SortOrder.AscendingOrder)
        self.assertEqual(order(), ["z (1)", "a", "b"])
        demos.topLevelItem(0).setExpanded(False)
        demos.topLevelItem(2).setSelected(True)
        demos.show_demos([Demo("b.dm3", 3), Demo("z/c.dm3", 2)])
        self.assertFalse(demos.topLevelItem(0).isExpanded())
        self.assertEqual([demo.path for demo in demos.picked()], ["b.dm3"])


class Launcher(Case):
    def test_starts_from_anywhere(self):
        script = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "mohreplay.py")
        kwargs = {"start_new_session": True} if sys.platform != "win32" else {}
        started = subprocess.Popen(
            [sys.executable, script, "--exe", self.settings.exe, "--game", self.settings.game, "--demos",
             self.settings.demos, self.demo("a")],
            cwd=self.home,
            env=os.environ | {"TMPDIR": self.path("tmp"), "TEMP": self.path("tmp"), "TMP": self.path("tmp")},
            **kwargs,
        )

        def stop_tree() -> None:
            if sys.platform == "win32":
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(started.pid)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            else:
                try:
                    os.killpg(started.pid, signal.SIGKILL)  # and the game with it
                except ProcessLookupError:
                    pass
            started.wait()
        self.addCleanup(stop_tree)

        deadline = time.monotonic() + 10
        seen = b""
        while time.monotonic() < deadline:
            if os.path.exists(self.log):
                with open(self.log, "rb") as file:
                    seen = file.read()
                if seen.startswith(b"demo d1\n"):
                    break
            time.sleep(0.02)
        self.assertTrue(seen.startswith(b"demo d1\n"), f"expected demo d1 in log, got {seen!r}")


class Skins(Case):
    def test_from_the_files(self):
        with zipfile.ZipFile(self.path("files", "main", "Pak0.pk3"), "w") as pak:
            for name in ("models/player/American_Army.tik", "models/player/german_x.tik", "models/player/me.tik",
                         "models/player/german_x_fps.tik", "models/weapons/m1.tik"):
                pak.writestr(name, "")
        with open(self.path("files", "main", "bad.pk3"), "w") as bad:
            bad.write("not a zip")
        skins = player_skins(self.settings.game)
        self.assertEqual(skins, ["american_army", "german_x", "me"])
        self.assertEqual(team_skins(skins, axis=False), ["american_army", "me"])
        self.assertEqual(team_skins(skins, axis=True), ["german_x", "me"])
        self.assertEqual(player_skins("/gone"), [])


if __name__ == "__main__":
    unittest.main()
