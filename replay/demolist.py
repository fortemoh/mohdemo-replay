"""The demos listed, in their folders."""

import posixpath
from datetime import datetime, timezone

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import QAbstractItemView, QHeaderView, QStyle, QTreeWidget, QTreeWidgetItem

from .text import clock, demo_name, shown
from .tool import Demo
from .widgets import icon, plain_tip

RULES = {"default": "Default", "realism": "Realism", "mixed": "Both"}
COLUMNS = ["Demo", "Player", "Length", "Map", "Recorder", "Rules", "Date"]
PLAYER, DATE = 1, 6
DEMO = Qt.ItemDataRole.UserRole


def _format_date(timestamp: int) -> str:
    try:
        return datetime.fromtimestamp(timestamp).strftime("%Y-%m-%d %H:%M")
    except (OSError, OverflowError, ValueError):
        return datetime.fromtimestamp(timestamp, timezone.utc).strftime("%Y-%m-%d %H:%M")


def columns(demo: Demo) -> list[str]:
    return [demo_name(demo.path), ", ".join(f"{player.name} ({player.count})" for player in demo.players),
            clock(demo.duration) if demo.duration else "", ", ".join(level.rsplit("/", 1)[-1] for level in demo.levels),
            demo.recorder, RULES.get(demo.rules, ""), _format_date(demo.date)]


def sort_key(demo: Demo, column: int) -> tuple:
    if column == PLAYER:
        return sum(player.count for player in demo.players), demo.path
    if COLUMNS[column] == "Length":
        return demo.duration, demo.path
    if column == DATE:
        return demo.date, demo.path
    return columns(demo)[column].lower(), demo.path


class DemoList(QTreeWidget):
    """Sorted here rather than by Qt, so folders stay first either way."""

    chosen = Signal(Demo)  # double-clicked

    def __init__(self):
        super().__init__(alternatingRowColors=True, rootIsDecorated=False, uniformRowHeights=True)
        self.setHeaderLabels(COLUMNS)
        self.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        header = self.header()
        header.setStretchLastSection(False)
        header.setSectionResizeMode(0, QHeaderView.ResizeMode.Stretch)
        header.setSectionsClickable(True)
        header.setSortIndicatorShown(True)
        header.setSortIndicator(DATE, Qt.SortOrder.DescendingOrder)
        header.sortIndicatorChanged.connect(lambda: self.show_demos(self._demos))
        self.itemActivated.connect(lambda item: item.data(0, DEMO) and self.chosen.emit(item.data(0, DEMO)))
        self._demos: list[Demo] = []
        self._items: dict[str, QTreeWidgetItem] = {}  # by the demo's path
        self._folders: dict[str, QTreeWidgetItem] = {}
        self._folded: set[str] = set()
        self.itemCollapsed.connect(lambda item: self._folded.add(item.data(0, DEMO + 1)))
        self.itemExpanded.connect(lambda item: self._folded.discard(item.data(0, DEMO + 1)))

    def show_demos(self, demos: list[Demo]) -> None:
        """Lists demos; those there before stay selected, and folders folded."""
        selected = {path for path, item in self._items.items() if item.isSelected()}
        header, place = self.header(), self.verticalScrollBar().value()
        column = header.sortIndicatorSection()
        ordered = sorted(demos, key=lambda demo: sort_key(demo, column),
                         reverse=header.sortIndicatorOrder() == Qt.SortOrder.DescendingOrder)
        by_folder: dict[str, list[QTreeWidgetItem]] = {}
        self.blockSignals(True)
        self.clear()
        self._demos, self._items, self._folders = demos, {}, {}
        for demo in ordered:
            item = self._items[demo.path] = QTreeWidgetItem(columns(demo))
            item.setData(0, DEMO, demo)
            item.setToolTip(0, plain_tip("\n".join(filter(None, (
                shown(demo.path), ", ".join(demo.levels), demo.server)))))
            by_folder.setdefault(posixpath.dirname(demo.path), []).append(item)
        for folder in sorted(by_folder, key=str.lower):
            self._folder(folder)
        for folder, items in by_folder.items():
            self._folder(folder).addChildren(items)
        for folder, item in self._folders.items():
            inside = sum(len(items) for path, items in by_folder.items() if f"{path}/".startswith(f"{folder}/"))
            item.setText(0, f"{shown(posixpath.basename(folder))} ({inside:,})")
            item.setExpanded(folder not in self._folded)
        for path in selected & self._items.keys():
            self._items[path].setSelected(True)
        self.blockSignals(False)
        self.setRootIsDecorated(bool(self._folders))
        self.setColumnHidden(PLAYER, not any(demo.players for demo in demos))
        for column in range(1, len(COLUMNS)):
            self.resizeColumnToContents(column)
        self.verticalScrollBar().setValue(place)
        self.itemSelectionChanged.emit()

    def _folder(self, folder: str) -> QTreeWidgetItem:
        """The item of a folder in the one opened, the list's root for that one."""
        if not folder:
            return self.invisibleRootItem()
        if folder not in self._folders:
            item = self._folders[folder] = QTreeWidgetItem()
            item.setData(0, DEMO + 1, folder)
            item.setIcon(0, icon("folder", QStyle.StandardPixmap.SP_DirIcon))
            self._folder(posixpath.dirname(folder)).addChild(item)
        return self._folders[folder]

    def select_paths(self, paths: set[str]) -> int:
        """Selects the listed demos in paths, expanding their folders. Returns how many matched."""
        self.blockSignals(True)
        self.clearSelection()
        first, matched = None, 0
        for path in paths:
            item = self._items.get(path)
            if not item:
                continue
            parent = item.parent()
            while parent:
                self._folded.discard(parent.data(0, DEMO + 1))
                parent.setExpanded(True)
                parent = parent.parent()
            item.setSelected(True)
            first = first or item
            matched += 1
        self.blockSignals(False)
        if first:
            self.scrollToItem(first)
        self.itemSelectionChanged.emit()
        return matched

    def picked(self) -> list[Demo]:
        """The demos selected, or in the folders selected, else all, in their order here."""
        def demos_in(item: QTreeWidgetItem, whole: bool) -> list[Demo]:
            whole = whole or item.isSelected()
            demo = item.data(0, DEMO)
            if demo:
                return [demo] if whole else []
            return [demo for i in range(item.childCount()) for demo in demos_in(item.child(i), whole)]
        return demos_in(self.invisibleRootItem(), not self.selectedItems())
