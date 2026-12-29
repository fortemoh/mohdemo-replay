"""Settings: where the game is, how videos are made and the words starred out."""

import os

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QDialog, QDialogButtonBox, QFormLayout, QGroupBox, QLabel, QLineEdit, QMessageBox,
    QPlainTextEdit, QPushButton, QSlider, QTabWidget, QVBoxLayout, QWidget,
)

from .runtime import has_game_files, normalize_game_folder
from .settings import CENSOR_WORDS, CODECS, Settings, parse_size
from .widgets import PathField, faint, on_click, row


def menu(options, chosen, editable: bool = False) -> QComboBox:
    box = QComboBox(editable=editable)
    box.addItems([str(option) for option in options])
    box.setCurrentText(str(chosen))
    return box


class SettingsDialog(QDialog):
    """Changes settings when it's accepted."""

    def __init__(self, settings: Settings, parent: QWidget | None = None, tab: str = "Setup"):
        super().__init__(parent)
        self.setWindowTitle("Settings")
        self.setMinimumWidth(640)
        self._settings = settings
        self.tabs = QTabWidget()
        for name, page in (("Setup", self._setup()), ("Video", self._video()), ("Censor", self._censor())):
            self.tabs.addTab(page, name)
            if name == tab:
                self.tabs.setCurrentWidget(page)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        box = QVBoxLayout(self)
        box.addWidget(self.tabs)
        box.addWidget(buttons)

    def _setup(self) -> QWidget:
        page = QWidget()
        form = QFormLayout(page)
        self.exe = PathField(self._settings.exe, "The game program", folder=False)
        self.exe.setToolTip("MoHAA Reloaded built from this repository, with mohdemo next to it")
        self.game = PathField(self._settings.game, "The folder with the game files", folder=True)
        self.game.setToolTip("The folder with main/Pak0.pk3")
        self.ffmpeg = PathField(self._settings.encoding.ffmpeg, "The FFmpeg program", folder=False)
        if not self._settings.game:
            bundled = os.path.isfile(self._settings.exe) and bool(self._settings.encoding.ffmpeg)
            hint = QLabel(
                "The game engine and FFmpeg are already included. Choose your Medal of Honor: Allied Assault "
                "folder below (the one with main/Pak0.pk3). Nothing inside it is modified."
                if bundled else
                "Choose your Medal of Honor: Allied Assault folder (the one with main/Pak0.pk3). "
                "Nothing inside it is modified."
            )
            hint.setWordWrap(True)
            form.addRow(hint)
        self._game_hint = faint(QLabel())
        self._game_hint.setWordWrap(True)
        self.game._edit.textChanged.connect(self._update_game_hint)
        self._update_game_hint()
        form.addRow("Game files folder", self.game)
        form.addRow("", self._game_hint)
        form.addRow("Game program", self.exe)
        form.addRow("FFmpeg program", self.ffmpeg)
        return page

    def _update_game_hint(self) -> None:
        folder = self.game.path()
        if not folder:
            self._game_hint.setText("Pick the folder containing main/Pak0.pk3.")
        elif has_game_files(normalize_game_folder(folder)):
            self._game_hint.setText("Found Allied Assault game files (main/Pak0.pk3).")
        elif os.path.isdir(folder):
            self._game_hint.setText("No main/Pak0.pk3 found here — pick the folder that has main inside it.")
        else:
            self._game_hint.setText("This folder doesn't exist.")

    def _video(self) -> QWidget:
        encoding = self._settings.encoding
        page = QWidget()
        form = QFormLayout(page)
        self.size = menu(["1280x720", "1920x1080", "2560x1440", "3840x2160"], encoding.size, editable=True)
        self.stretched = QCheckBox("Stretched 4:3 (1440x1080)", checked=encoding.stretched,
                                   toolTip="Renders at 1440x1080 (4:3) and stretches the video to 1920x1080 (16:9)")
        self.size.setEnabled(not encoding.stretched)
        self.stretched.toggled.connect(lambda on: self.size.setEnabled(not on))
        self.fps = menu([30, 60, 120], encoding.fps)
        self.blur = QCheckBox("Motion blur", checked=encoding.blur,
                              toolTip="What moves blurs over each frame's time, as with a camera: smoother motion, "
                                      "slower recording")
        self.quality = QSlider(Qt.Orientation.Horizontal, minimum=14, maximum=32, value=encoding.crf,
                               invertedAppearance=True)
        crf = QLabel(f"CRF {encoding.crf}")
        self.quality.valueChanged.connect(lambda value: crf.setText(f"CRF {value}"))
        self.sound = QCheckBox("Sound", checked=encoding.sound)
        self.bitrate = menu(["128k", "192k", "256k", "320k"], encoding.bitrate)
        self.bitrate.setEnabled(encoding.sound)
        self.sound.toggled.connect(self.bitrate.setEnabled)
        form.addRow("Size", row(self.size, self.stretched, None))
        form.addRow("Frames per second", row(self.fps, self.blur, None))
        quality = row(QLabel("Smaller"), self.quality, QLabel("Better"), crf)
        quality.setStretchFactor(self.quality, 1)
        form.addRow("Quality", quality)
        form.addRow("Audio", row(self.sound, self.bitrate, None))

        advanced = QGroupBox("Advanced")
        more = QFormLayout(advanced)
        self.codec = menu(CODECS, encoding.codec)
        self.advanced = QLineEdit(encoding.advanced, placeholderText="Instead of the codec and the quality")
        more.addRow("Codec", self.codec)
        more.addRow("FFmpeg options", self.advanced)
        form.addRow(advanced)
        return page

    def _censor(self) -> QWidget:
        look = self._settings.look
        page = QWidget()
        self.censor = QCheckBox("Star out these words in the players' names and the messages, in videos too",
                                checked=look.censor)
        self.censor_words = QPlainTextEdit(look.censor_words, toolTip=(
            "Separated by commas, found in each word however they're spelled: any case, letters repeated, look-alike "
            "digits and signs, accents, anything between the letters"))
        self.censor_words.setEnabled(look.censor)
        self.censor.toggled.connect(self.censor_words.setEnabled)
        box = QVBoxLayout(page)
        box.addWidget(self.censor)
        box.addWidget(self.censor_words, 1)
        box.addLayout(row(None, on_click(QPushButton("Default words"),
                                         lambda: self.censor_words.setPlainText(CENSOR_WORDS))))
        return page

    def accept(self) -> None:
        stretched = self.stretched.isChecked()
        size = parse_size(self.size.currentText())
        if not stretched and not size:
            self.tabs.setCurrentIndex(1)
            QMessageBox.warning(self, "Settings", "The video size should be like 1920x1080.")
            return
        settings, encoding, look = self._settings, self._settings.encoding, self._settings.look
        settings.exe, settings.game = self.exe.path(), normalize_game_folder(self.game.path())
        encoding.ffmpeg = self.ffmpeg.path()
        if size:
            encoding.size = f"{size[0]}x{size[1]}"
        encoding.stretched = stretched
        encoding.fps, encoding.blur = int(self.fps.currentText()), self.blur.isChecked()
        encoding.crf, encoding.codec = self.quality.value(), self.codec.currentText()
        encoding.sound, encoding.bitrate = self.sound.isChecked(), self.bitrate.currentText()
        encoding.advanced = self.advanced.text().strip()
        look.censor, look.censor_words = self.censor.isChecked(), self.censor_words.toPlainText().strip()
        super().accept()
