"""The two rows above the demos: which ones, and which frags in them."""

from PySide6.QtCore import Qt, QTimer, Signal
from PySide6.QtWidgets import (
    QCheckBox, QGridLayout, QHBoxLayout, QLabel, QLineEdit, QPushButton, QStyle, QToolButton, QWidget,
)

from .jobs import WEAPONS
from .settings import Settings
from .tool import Filter, Listing
from .widgets import TOGGLE_STYLE, NamesField, StayOpenMenu, choice, heading, icon, names_in, on_click, quoted, row

WEAPON_TIPS = {"sniper": "Springfield and KAR98 sniper", "rifle": "M1 Garand and KAR98", "smg": "Thompson and MP40",
               "mg": "StG 44 and BAR, the game's machine guns", "pistol": "Colt 45, P38 and the silenced pistol",
               "rocket": "Bazooka and Panzerschreck", "melee": "Hit with a gun's butt",
               "other": "Explosions, falls, being crushed…, and death messages not known"}
SOURCES = {"recorder": ("Recorder", "The recorder's own frags, while they play"),
           "followed": ("Specced", "The frags of the players the recorder spectated, while they followed them"),
           "unshown": ("Unspecced", "The frags made while the demo shows someone else, filmed from the fragger: when "
                                    "the demo has them for 3 s before, and their victim")}


class FilterBar(QWidget):
    changed = Signal()  # once typing stops
    folder_wanted = Signal()
    settings_wanted = Signal()

    def __init__(self, settings: Settings):
        super().__init__()
        self._settings = settings
        self._timer = QTimer(self, singleShot=True, interval=250, timeout=self._apply)
        later = self._timer.start

        self.search = QLineEdit(placeholderText="Search demos by name, map or player", clearButtonEnabled=True,
                                toolTip="Demos with all of these words in their name, a level or a player's name. "
                                        "Commas separate searches: \"pstn, tommeh\" finds the demos of either. A * is "
                                        "any one character")
        self.search.textChanged.connect(lambda: later())
        self.recorder = NamesField("Demos recorded by players whose names have one of these, separated by commas",
                                   "The recorders, those of the most demos first")
        menu_tip = "The players of the demos listed, those with the most frags first"
        self.killer = NamesField("Frags by players whose names have one of these, separated by commas, while they're "
                                 "shown", menu_tip)
        self.victim = NamesField("Frags of players whose names have one of these, separated by commas", menu_tip)
        for field in (self.recorder, self.killer, self.victim):
            field.textChanged.connect(lambda: later())
        self.rules = choice({"": "All", "default": "Default", "realism": "Realism"}, settings.rules)
        self.rules.setToolTip("Default or realism servers, told by the speeds of the recorder's weapons")
        self.rules.currentIndexChanged.connect(lambda: later())
        self.short = QCheckBox("Short demos", checked=settings.short,
                               toolTip="Lists the demos under 5 minutes that have frags too")
        self.great = QCheckBox("Great", toolTip=(
            "Leaves out the sniper frags made with the scope on for over a second while standing still, unless in a "
            "streak (frags at most 5 s apart)"))
        self.objective = QCheckBox("Obj maps", toolTip="Only the frags made on the objective maps, as obj_team4")
        for box in (self.short, self.great, self.objective):
            box.toggled.connect(lambda: later())

        self.weapon = QToolButton(popupMode=QToolButton.ToolButtonPopupMode.InstantPopup,
                                  toolTip="Frags made with these weapons, as the death messages tell")
        menu = StayOpenMenu(self.weapon)
        menu.setToolTipsVisible(True)
        self.weapons = {}
        for weapon, label in WEAPONS.items():
            action = self.weapons[weapon] = menu.addAction(label)
            action.setCheckable(True)
            action.setToolTip(WEAPON_TIPS.get(weapon, ""))
            action.toggled.connect(self._weapons_changed)
        menu.addSeparator()
        menu.addAction("Any weapon", lambda: [action.setChecked(False) for action in self.weapons.values()])
        self.weapon.setMenu(menu)

        self.sources = {}
        sources = QHBoxLayout(spacing=0)
        for source, (label, tip) in SOURCES.items():
            button = self.sources[source] = QPushButton(label, checkable=True, toolTip=tip, styleSheet=TOGGLE_STYLE)
            button.setChecked(source in settings.sources)
            button.toggled.connect(lambda: later())
            sources.addWidget(button)

        beside = Qt.ToolButtonStyle.ToolButtonTextBesideIcon
        self.folder = on_click(QToolButton(toolButtonStyle=beside), self.folder_wanted.emit)
        self.folder.setIcon(icon("folder-open", QStyle.StandardPixmap.SP_DirOpenIcon))
        setup = on_click(QToolButton(toolButtonStyle=beside, text="Settings…"), self.settings_wanted.emit)
        setup.setIcon(icon("configure", QStyle.StandardPixmap.SP_FileDialogDetailedView))

        demos = row(self.folder, self.search, 6, QLabel("Recorder"), self.recorder, 6, QLabel("Rules"), self.rules, 6,
                    self.short, 6, setup)
        demos.setStretchFactor(self.search, 4)
        demos.setStretchFactor(self.recorder, 2)
        frags = row(QLabel("Fragger"), self.killer, 6, QLabel("Victim"), self.victim, 6, QLabel("Weapon"), self.weapon,
                    6, QLabel("From"), 0, 6, self.great, self.objective)
        frags.insertLayout(frags.count() - 3, sources)
        frags.setStretchFactor(self.killer, 3)
        frags.setStretchFactor(self.victim, 2)
        grid = QGridLayout(self)
        grid.setContentsMargins(0, 0, 0, 0)
        for line, (label, layout) in enumerate((("Demos", demos), ("Frags", frags))):
            grid.addWidget(heading(label), line, 0)
            grid.addLayout(layout, line, 1)
        self._weapons_changed()
        self._timer.stop()

    def filter(self) -> Filter:
        return Filter(searches=names_in(self.search.text()),
                      recorders=self.recorder.names(), rules=self.rules.currentData(), short=self.short.isChecked(),
                      killers=self.killer.names(), victims=self.victim.names(),
                      weapons=[weapon for weapon, action in self.weapons.items() if action.isChecked()],
                      sources=[source for source, button in self.sources.items() if button.isChecked()],
                      great=self.great.isChecked(), objective=self.objective.isChecked())

    def set_filter(self, chosen: Filter, emit: bool = True) -> None:
        """Restores all controls to chosen, emitting changed at most once."""
        self._timer.stop()
        widgets = (self.search, self.recorder, self.killer, self.victim, self.rules,
                   self.short, self.great, self.objective, *self.weapons.values(), *self.sources.values())
        for widget in widgets:
            widget.blockSignals(True)
        try:
            self.search.setText(", ".join(quoted(word) for word in chosen.searches))
            self.recorder.setText(", ".join(quoted(name) for name in chosen.recorders))
            self.killer.setText(", ".join(quoted(name) for name in chosen.killers))
            self.victim.setText(", ".join(quoted(name) for name in chosen.victims))
            self.rules.setCurrentIndex(max(0, self.rules.findData(chosen.rules)))
            self.short.setChecked(chosen.short)
            self.great.setChecked(chosen.great)
            self.objective.setChecked(chosen.objective)
            for weapon, action in self.weapons.items():
                action.setChecked(weapon in chosen.weapons)
            for source, button in self.sources.items():
                button.setChecked(source in chosen.sources)
            self.weapon.setText(", ".join(WEAPONS[w] for w in WEAPONS if w in chosen.weapons) or "Any weapon")
        finally:
            for widget in widgets:
                widget.blockSignals(False)
        self._settings.rules, self._settings.short, self._settings.sources = chosen.rules, chosen.short, chosen.sources
        if emit:
            self.changed.emit()

    def show_names(self, listing: Listing) -> None:
        self.recorder.known = listing.recorders
        self.killer.known = listing.fraggers
        self.victim.known = listing.victims

    def _weapons_changed(self) -> None:
        self.weapon.setText(", ".join(WEAPONS[weapon] for weapon in self.filter().weapons) or "Any weapon")
        self._timer.start()

    def _apply(self) -> None:
        chosen = self.filter()
        self._settings.rules, self._settings.short, self._settings.sources = chosen.rules, chosen.short, chosen.sources
        self.changed.emit()
