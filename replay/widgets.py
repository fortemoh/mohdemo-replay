"""Small widgets the windows share."""

import csv
import html
from collections.abc import Callable

from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QColor, QIcon, QPainter, QPalette, QPixmap
from PySide6.QtWidgets import (
    QApplication, QButtonGroup, QComboBox, QFileDialog, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem,
    QMenu, QPushButton, QStyle, QWidget, QWidgetAction,
)

from .tool import Tally

RED = "#da4453"
TOGGLE_STYLE = """
QPushButton { padding: 5px 10px; border: 1px solid palette(mid); }
QPushButton:hover { border-color: palette(highlight); }
QPushButton:checked { background: palette(highlight); color: palette(highlighted-text); }
"""


def icon(name: str, fallback: QStyle.StandardPixmap) -> QIcon:
    """The desktop's icon of that name."""
    return QIcon.fromTheme(name, QApplication.style().standardIcon(fallback))


def record_icon() -> QIcon:
    """A red dot."""
    pixmap = QPixmap(32, 32)
    pixmap.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor(RED))
    painter.drawEllipse(5, 5, 22, 22)
    painter.end()
    return QIcon(pixmap)


def heading(text: str) -> QLabel:
    label = QLabel(text)
    font = label.font()
    font.setBold(True)
    label.setFont(font)
    return label


def faint(label: QLabel) -> QLabel:
    """label, in the color of placeholder text."""
    label.setForegroundRole(QPalette.ColorRole.PlaceholderText)
    return label


def plain_tip(text: str) -> str:
    """A tooltip that shows text as it is: a name like <KoS>Bob isn't HTML."""
    return f"<p style='white-space:pre-wrap'>{html.escape(text)}</p>"


def row(*items: QWidget | int | None) -> QHBoxLayout:
    """Widgets side by side: a number is a space, None one that stretches."""
    layout = QHBoxLayout()
    for item in items:
        if item is None:
            layout.addStretch(1)
        elif isinstance(item, int):
            layout.addSpacing(item)
        else:
            layout.addWidget(item)
    return layout


def choice(options: dict, chosen) -> QComboBox:
    """A menu of {value: label}."""
    menu = QComboBox()
    for value, label in options.items():
        menu.addItem(label, value)
    menu.setCurrentIndex(max(0, menu.findData(chosen)))
    return menu


class Switch(QWidget):
    """One choice from {value: label}, shown as toggle buttons side by side."""

    def __init__(self, options: dict, chosen, tips: dict | None = None):
        super().__init__()
        self._group = QButtonGroup(self)
        self._group.setExclusive(True)
        self.buttons: dict = {}
        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)
        for value, label in options.items():
            button = QPushButton(label, checkable=True, autoDefault=False, styleSheet=TOGGLE_STYLE,
                                 toolTip=(tips or {}).get(value, ""))
            self.buttons[value] = button
            self._group.addButton(button)
            layout.addWidget(button)
        self.buttons.get(chosen, next(iter(self.buttons.values()))).setChecked(True)

    def current(self):
        return next(value for value, button in self.buttons.items() if button.isChecked())

    def set_current(self, value) -> None:
        if value in self.buttons:
            self.buttons[value].setChecked(True)


class PathField(QWidget):
    """A path, with a button to look for it."""

    changed = Signal(str)

    def __init__(self, path: str, title: str, folder: bool):
        super().__init__()
        self._title, self._folder = title, folder
        self._edit = QLineEdit(path)
        self._edit.textChanged.connect(self.changed)
        browse = QPushButton("Browse…", autoDefault=False)
        browse.clicked.connect(self._browse)
        layout = row(self._edit, browse)
        layout.setContentsMargins(0, 0, 0, 0)
        self.setLayout(layout)

    def path(self) -> str:
        return self._edit.text().strip()

    def _browse(self) -> None:
        path = (QFileDialog.getExistingDirectory(self, self._title, self.path()) if self._folder else
                QFileDialog.getOpenFileName(self, self._title, self.path())[0])
        if path:
            self._edit.setText(path)


class StayOpenMenu(QMenu):
    """Its checkable actions are ticked without closing it."""

    def mouseReleaseEvent(self, event) -> None:
        action = self.activeAction()
        if action and action.isCheckable():
            action.trigger()
        else:
            super().mouseReleaseEvent(event)


class NamesField(QLineEdit):
    """Parts of names, separated by commas; one with a comma in it is between quotes.
    Its menu lists the names there are, to tick."""

    ROWS = 15  # the menu shows at once

    def __init__(self, tip: str, menu_tip: str):
        super().__init__(placeholderText="Anyone", clearButtonEnabled=True, toolTip=tip)
        self.known: list[Tally] = []
        down = self.addAction(icon("go-down", QStyle.StandardPixmap.SP_ArrowDown),
                              QLineEdit.ActionPosition.TrailingPosition)
        down.setToolTip(menu_tip)
        down.triggered.connect(self._open_menu)

    def names(self) -> list[str]:
        return names_in(self.text())

    def toggle(self, name: str) -> None:
        names = self.names()
        others = [other for other in names if other.lower() != name.lower()]
        self.setText(", ".join(quoted(other) for other in (others if len(others) < len(names) else [*names, name])))

    def _open_menu(self) -> None:
        menu = StayOpenMenu(self)
        menu.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        if self.known:
            action = QWidgetAction(menu)
            action.setDefaultWidget(self.names_list())
            menu.addAction(action)
        else:
            menu.addAction("Nobody in the demos listed").setEnabled(False)
        menu.popup(self.mapToGlobal(self.rect().bottomLeft()))

    def names_list(self) -> QListWidget:
        """The names known, those in the field ticked."""
        chosen = {name.lower() for name in self.names()}
        names = QListWidget(uniformItemSizes=True, frameShape=QListWidget.Shape.NoFrame)
        for known in self.known:
            item = QListWidgetItem(f"{known.name} ({known.count:,})", names)
            item.setData(Qt.ItemDataRole.UserRole, known.name)
            item.setFlags(Qt.ItemFlag.ItemIsEnabled)  # a click anywhere on it ticks it, not only on its box
            item.setCheckState(Qt.CheckState.Checked if known.name.lower() in chosen else Qt.CheckState.Unchecked)

        def clicked(item: QListWidgetItem) -> None:
            ticked = item.checkState() == Qt.CheckState.Checked
            item.setCheckState(Qt.CheckState.Unchecked if ticked else Qt.CheckState.Checked)
            self.toggle(item.data(Qt.ItemDataRole.UserRole))
        names.itemClicked.connect(clicked)
        names.setFixedHeight(min(len(self.known), self.ROWS) * names.sizeHintForRow(0))
        names.setMinimumWidth(names.sizeHintForColumn(0) + names.verticalScrollBar().sizeHint().width())
        return names


def names_in(text: str) -> list[str]:
    """The names separated by commas in text; one between quotes can have some."""
    names = next(csv.reader([text], skipinitialspace=True), [])
    return [name.strip() for name in names if name.strip()]


def quoted(name: str) -> str:
    """name as names_in() reads it."""
    return '"' + name.replace('"', '""') + '"' if "," in name or name.startswith('"') else name


def on_click(button, action: Callable[[], None], tip: str = ""):
    """button, doing action; Enter in a dialog isn't for it."""
    if isinstance(button, QPushButton):
        button.setAutoDefault(False)
    button.clicked.connect(lambda: action())
    button.setToolTip(tip)
    return button
