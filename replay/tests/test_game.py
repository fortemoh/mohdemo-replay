"""The game's process, with a fake one."""

import os
import sys
import time
import unittest

from replay.game import BINDS, Game, look_cvars, video_cvars, window_cvars
from replay.settings import Encoding, Look, config_path

from .support import Case


class GameTest(Case):
    def start(self) -> Game:
        game = self.game = Game(self.settings.exe, self.settings.game, look_cvars(Look(), False) | window_cvars())
        self.heard = []
        for name in ("over", "failed", "exited"):
            getattr(game, name).connect(lambda *what, name=name: self.heard.append((name, *what)))
        game.start()
        self.addCleanup(self.end)
        self.signals = (game.over, game.failed, game.exited)
        return game

    def end(self) -> None:
        self.game._process.kill()
        self.game._process.waitForFinished()

    def stop(self, game: Game) -> str:
        game.stop()
        self.wait(lambda: self.heard and self.heard[-1][0] == "exited", game.exited)
        return self.heard[-1][1]

    def test_plays_clips_then_another_demo(self):
        game = self.start()
        for name in ("a", "b"):
            self.heard.clear()
            game.play(self.demo(name), ["1000 3000 recorded -1 0", "9000 9500 eyes 7 0"])
            self.wait(lambda: self.heard, *self.signals)
            self.assertEqual((self.heard[0][0], self.heard[0][1].clip), ("over", 2))
        self.assertEqual(self.stop(game), "")

    def test_no_text_of_the_user_reaches_a_command(self):
        game = self.start()
        game.play(self.demo("x; quit; été" if sys.platform == "win32" else b"x\"; quit; \xe9\xff"),
                  ["0 1000 recorded -1 0"])
        self.wait(lambda: self.heard, *self.signals)
        self.assertEqual(self.heard[0][0], "over")
        self.assertEqual(self.commands(), ["demo d1", "demoack 1", "demoevents d1.events", "democlips d1.clips",
                                           "demoack 2"])

    def test_an_error_is_told_and_the_game_goes_on(self):
        game = self.start()
        game.play(self.demo("a", fails="load"), [])
        self.wait(lambda: self.heard, *self.signals)
        self.assertEqual(self.heard, [("failed", "Couldn't load maps/dm/custom.bsp")])
        game.play(self.demo("b"), ["0 1000 recorded -1 0"])
        self.wait(lambda: len(self.heard) > 1, *self.signals)
        self.assertEqual(self.heard[1][0], "over")

    def test_a_demo_the_tool_cant_read_is_told(self):
        game = self.start()
        game.play(self.demo("a", bad="It isn't a demo"), ["0 1000 recorded -1 0"])
        self.wait(lambda: self.heard, *self.signals)
        self.assertEqual(self.heard, [("failed", "What's in the demo couldn't be read")])

    def test_whole_demo_with_marks_that_change(self):
        game = self.start()
        game.play(self.demo("a"), ["1000 2000 recorded -1 0"], whole=True)
        self.wait(lambda: game.state.time > 3000, game.advanced)
        game.mark(["5000 6000 recorded -1 0", "7000 8000 recorded -1 0"])
        self.wait(lambda: self.commands()[-1] == "demoack 3", game.advanced)
        self.assertEqual(self.commands().count("democlips d1.clips all"), 2)
        self.assertEqual(self.heard, [])

    def test_crash(self):
        game = self.start()
        game.play(self.demo("a", fails="crash", at=2000), ["0 9000 recorded -1 0"])
        self.wait(lambda: self.heard, *self.signals)
        self.assertEqual(self.heard, [("exited", "The game crashed")])

    def test_cant_start(self):
        self.settings.exe = self.path("bin", "gone")
        game = self.start()
        self.wait(lambda: self.heard, *self.signals)
        self.assertIn("Couldn't start " + self.settings.exe, self.heard[0][1])
        self.assertFalse(game.answered)

    def test_stopping_never_waits(self):
        self.setenv(FAKE_GAME="deaf")
        game = self.start()
        game._quitter.setInterval(20)
        game.play(self.demo("a"), [], whole=True)
        self.wait(lambda: game.state.time > 0, game._poller.timeout)
        before = time.monotonic()
        game.stop()
        self.assertLess(time.monotonic() - before, 0.05)
        self.wait(lambda: self.heard, *self.signals)
        self.assertEqual(self.heard, [("exited", "")])

    def test_settings_changed_in_the_game_are_kept_but_nowhere_in_its_folder(self):
        os.makedirs(self.path("config", "mohreplay"))
        with open(config_path("omconfig.cfg"), "w", encoding="latin-1") as file:
            file.write('seta name "pstn"\n')
        game = self.start()
        home = game._home
        game.play(self.demo("a"), ["0 1000 recorded -1 0"])
        self.wait(lambda: self.heard, *self.signals)
        self.stop(game)
        with open(config_path("omconfig.cfg"), encoding="latin-1") as file:
            self.assertEqual(file.read(), 'seta name "pstn"\nseta sensitivity "3"\nbind F5 "screenshot"\n')
        self.assertEqual([len(files) for _, _, files in os.walk(self.settings.game)], [0, 0])
        self.assertFalse(os.path.exists(home))

    def test_the_users_autoexec_runs_first(self):
        with open(self.path("files", "main", "autoexec.cfg"), "wb") as file:
            file.write(b'set name "\xe9"\nset cg_fov 100')
        game = self.start()
        with open(os.path.join(game._main, "autoexec.cfg"), "rb") as file:
            lines = file.read().splitlines()
        self.assertEqual(lines[:3], [b'set name "\xe9"', b"set cg_fov 100", b'set cg_fov "80"'])
        self.assertIn(b'bind PAUSE "demopause"', lines)

    def test_look(self):
        cvars = look_cvars(Look(recorder_camera="behind", followed_camera="eyes", viewmodel="none", axis_skin="german_x"),
                           True)
        self.assertEqual([cvars[name] for name in ("cl_demoRecorderView", "cl_demoFollowedView", "cg_drawviewmodel",
                                                   "cg_followedGermanModel", "r_motionBlur", "r_saturation")],
                         ["behind", "eyes", "0", "german_x", "1", "1.1"])
        self.assertEqual(look_cvars(Look(viewmodel="weapon"), False)["cg_drawviewmodel"], "1")
        self.assertEqual(look_cvars(Look(viewmodel="full"), False)["cg_drawviewmodel"], "2")
        self.assertIn("democlip next", BINDS["UPARROW"])

    def test_video_cvars_stretched(self):
        normal = video_cvars(Encoding(size="1920x1080"))
        self.assertEqual((normal["r_customwidth"], normal["r_customheight"]), ("1920", "1080"))
        self.assertNotIn("scale=", normal["cl_videoOptions"])

        stretched = video_cvars(Encoding(size="2560x1440", stretched=True))
        self.assertEqual((stretched["r_customwidth"], stretched["r_customheight"]), ("1440", "1080"))
        self.assertTrue(stretched["cl_videoOptions"].startswith("-vf scale=1920:1080:flags=lanczos,setsar=1 -c:v libx264"))

        if sys.platform == "win32":
            nvenc = video_cvars(Encoding(codec="Hardware H.264 (NVENC)", stretched=True))
            self.assertIn("-vf scale=1920:1080:flags=lanczos,setsar=1 -c:v h264_nvenc", nvenc["cl_videoOptions"])
            self.assertEqual(nvenc["cl_videoOptions"].count("-vf"), 1)
        else:
            vaapi = video_cvars(Encoding(codec="Hardware H.264", stretched=True))
            self.assertIn("-vf scale=1920:1080:flags=lanczos,setsar=1,format=nv12,hwupload ", vaapi["cl_videoOptions"])
            self.assertEqual(vaapi["cl_videoOptions"].count("-vf"), 1)

        chained = video_cvars(Encoding(advanced="-vf format=nv12,hwupload -c:v libx264", stretched=True))
        self.assertEqual(chained["cl_videoOptions"],
                         "-vf scale=1920:1080:flags=lanczos,setsar=1,format=nv12,hwupload -c:v libx264")

        custom = video_cvars(Encoding(advanced="-vf 'eq=gamma=1.1, hue=s=1.2' -c:v libx264", stretched=True))
        self.assertEqual(custom["cl_videoOptions"],
                         "-vf 'scale=1920:1080:flags=lanczos,setsar=1,eq=gamma=1.1, hue=s=1.2' -c:v libx264")


if __name__ == "__main__":
    unittest.main()
