"""Runtime auto-detection, frozen-app env cleanup and game-folder checks."""

import os
import unittest

from PySide6.QtCore import QProcessEnvironment

from replay.runtime import (
    FFMPEG, GAME, apply_defaults, clean_process_env, find_bundled_exe, find_bundled_ffmpeg, find_demos_folder,
    find_game_folder, has_game_files, normalize_game_folder,
)
from replay.settings import Encoding, Settings
from replay.settings_dialog import SettingsDialog

from .support import Case


class RuntimeTest(Case):
    def _touch(self, *parts: str) -> str:
        path = self.path(*parts)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb"):
            pass
        return path

    def test_has_game_files_case_insensitive_and_normalize(self):
        game = self.path("MOHAA")
        self.assertFalse(has_game_files(game))
        self._touch("MOHAA", "MAIN", "pak0.pk3")
        self.assertTrue(has_game_files(game))
        self.assertEqual(normalize_game_folder(os.path.join(game, "MAIN")), os.path.normpath(game))
        self.assertEqual(normalize_game_folder(game), os.path.normpath(game))

    def test_find_bundled_exe_and_ffmpeg(self):
        bundle = self.path("bundle")
        exe = self._touch("bundle", GAME)
        ffmpeg = self._touch("bundle", FFMPEG)
        self.assertEqual(find_bundled_exe(bundle), exe)
        self.assertEqual(find_bundled_ffmpeg(bundle), ffmpeg)

        dev = self.path("dev")
        dev_exe = self._touch("dev", ".cmake", "RelWithDebInfo", GAME)
        self.assertEqual(find_bundled_exe(dev), dev_exe)
        self.assertEqual(find_bundled_ffmpeg(dev), "")

    def test_find_game_and_demos_folder(self):
        empty_game = self.path("empty_game")
        self._touch("empty_game", "main", "Pak0.pk3")
        os.makedirs(self.path("empty_game", "main", "demos"))
        self.assertEqual(find_game_folder([self.path("missing"), empty_game]), os.path.normpath(empty_game))
        self.assertEqual(find_demos_folder(empty_game), "")

        self._touch("empty_game", "main", "demos", "match.dm_8")
        self.assertEqual(find_demos_folder(empty_game), self.path("empty_game", "main", "demos"))

    def test_apply_defaults_fills_missing_and_refreshes_appimage_mount(self):
        bundle = self.path("pkg")
        exe = self._touch("pkg", GAME)
        ffmpeg = self._touch("pkg", FFMPEG)
        self._touch("pkg", "main", "Pak0.pk3")
        self._touch("pkg", "main", "demos", "clip.dm3")

        settings = Settings(encoding=Encoding(ffmpeg="/some/system/ffmpeg"))
        apply_defaults(settings, base=bundle, first_run=True, detect_game=True)
        self.assertEqual(settings.exe, exe)
        self.assertEqual(settings.encoding.ffmpeg, ffmpeg)
        self.assertEqual(settings.game, os.path.normpath(bundle))
        self.assertEqual(settings.demos, self.path("pkg", "main", "demos"))

        # Ephemeral AppImage mount paths are always updated on next launch
        stale = Settings(
            exe="/tmp/.mount_MoH-De123456/usr/bin/" + GAME,
            encoding=Encoding(ffmpeg="/tmp/.mount_MoH-De123456/usr/bin/" + FFMPEG),
        )
        apply_defaults(stale, base=bundle, first_run=False, detect_game=False)
        self.assertEqual(stale.exe, exe)
        self.assertEqual(stale.encoding.ffmpeg, ffmpeg)

        # Existing explicit paths chosen by the user are preserved
        custom_exe = self._touch("custom", GAME)
        custom_ffmpeg = self._touch("custom", FFMPEG)
        custom = Settings(exe=custom_exe, encoding=Encoding(ffmpeg=custom_ffmpeg))
        apply_defaults(custom, base=bundle, first_run=False, detect_game=False)
        self.assertEqual(custom.exe, custom_exe)
        self.assertEqual(custom.encoding.ffmpeg, custom_ffmpeg)

    def test_clean_process_env_restores_ld_library_path_when_frozen_on_linux(self):
        env = QProcessEnvironment()
        env.insert("LD_LIBRARY_PATH", "/tmp/.mount_abc/_internal")
        env.insert("LD_LIBRARY_PATH_ORIG", "/usr/local/lib")
        cleaned = clean_process_env(env, frozen=True, platform="linux")
        self.assertEqual(cleaned.value("LD_LIBRARY_PATH"), "/usr/local/lib")

        no_orig = QProcessEnvironment()
        no_orig.insert("LD_LIBRARY_PATH", "/tmp/.mount_abc/_internal")
        cleaned_no_orig = clean_process_env(no_orig, frozen=True, platform="linux")
        self.assertFalse(cleaned_no_orig.contains("LD_LIBRARY_PATH"))

        unfrozen = clean_process_env(no_orig, frozen=False, platform="linux")
        self.assertEqual(unfrozen.value("LD_LIBRARY_PATH"), "/tmp/.mount_abc/_internal")

        win = clean_process_env(no_orig, frozen=True, platform="win32")
        self.assertEqual(win.value("LD_LIBRARY_PATH"), "/tmp/.mount_abc/_internal")

    def test_settings_dialog_normalizes_main_subfolder(self):
        game = self.path("retail")
        self._touch("retail", "main", "Pak0.pk3")
        settings = Settings(exe=self.settings.exe, game="", encoding=Encoding(ffmpeg=self.settings.encoding.ffmpeg))
        dialog = SettingsDialog(settings)
        self.addCleanup(dialog.deleteLater)
        dialog.game._edit.setText(os.path.join(game, "main"))
        dialog.accept()
        self.assertEqual(settings.game, os.path.normpath(game))


if __name__ == "__main__":
    unittest.main()
