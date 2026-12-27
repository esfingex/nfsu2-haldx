#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Desktop save editor for NFSU2 profiles (PySide6).

Only owned, unlocked career/garage cars are listed, one tab per car.  Each
tab exposes the performance categories the car already owns (missing
categories stay locked), can preview physics metrics and offers an automatic
fine-tuning optimizer that adjusts the car's five dyno setups (suspension,
grip, brakes, aero, NOS, ECU/turbo curves) for the parts it already has.
Performance category levels are never upgraded automatically.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import time
from pathlib import Path

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QComboBox,
    QFileDialog,
    QFormLayout,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QSpinBox,
    QTabWidget,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

import save_tool

HERE = Path(__file__).resolve().parent
CLI = HERE / "save_tool.py"


def default_profile() -> str:
    env = os.environ.get("NFSU2_PROFILE") or os.environ.get("NFSU2_SAVE_DIR")
    if env:
        return env
    home = Path.home()
    candidates = [home / ".wine/drive_c/Program Files (x86)/Need for Speed Underground 2/NFS Underground 2"]
    users = home / ".wine/drive_c/users"
    if users.is_dir():
        for user in users.iterdir():
            candidates.append(user / "AppData/Local/NFS Underground 2")
    for root in candidates:
        if not root.is_dir():
            continue
        for folder in sorted(root.iterdir()):
            if not folder.is_dir():
                continue
            profile = folder / folder.name
            if profile.is_file() and profile.stat().st_size == save_tool.PROFILE_SIZE:
                return str(folder)
    return ""


def format_metrics(metrics: dict[str, object] | None) -> str:
    if metrics is None:
        return "Métricas no disponibles (falta GLOBAL/GLOBALB.BUN)"
    return (
        f"{metrics['power_hp']:.0f} hp ({metrics['power_kw']:.0f} kW) · "
        f"{metrics['torque_nm']:.0f} Nm · {metrics['mass_kg']:.0f} kg · "
        f"{metrics['top_speed_kmh']:.0f} km/h · rating {metrics['rating']:.0f} "
        f"(clase {metrics['class']})"
    )


class CarTab(QWidget):
    def __init__(self, editor: "SaveEditor", car: dict[str, object],
                 catalog: save_tool.PerformanceCatalog | None):
        super().__init__()
        self.editor = editor
        self.car = car
        self.catalog = catalog
        self.combos: dict[int, QComboBox] = {}
        self.initial: dict[int, int] = {}
        self.owned_categories: set[int] = set()
        self.pending_tuning: list[bytes] | None = None
        self.original_setups: list[bytes] = list(car["tuning_setups"])

        layout = QVBoxLayout(self)
        title = QLabel(
            f"<b>{car['name']}</b> — {car['car_id']} — {car['parts']} partes visuales/rendimiento"
        )
        layout.addWidget(title)

        tuning_row = QHBoxLayout()
        tuning_row.addWidget(QLabel("Ajuste fino por modo:"))
        self.mode_combo = QComboBox()
        for index, setup in enumerate(car["tuning_setups"]):
            changed = save_tool.tuning_custom_count(setup)
            state = "por defecto" if changed == 0 else f"{changed} cambios"
            self.mode_combo.addItem(f"{save_tool.TUNING_MODE_NAMES[index]} ({state})")
        tuning_row.addWidget(self.mode_combo, 1)
        layout.addLayout(tuning_row)

        self.metrics_label = QLabel()
        self.metrics_label.setWordWrap(True)
        layout.addWidget(self.metrics_label)

        box = QGroupBox("Categorías de rendimiento")
        grid = QGridLayout(box)
        grid.addWidget(QLabel("Categoría"), 0, 0)
        grid.addWidget(QLabel("Actual"), 0, 1)
        grid.addWidget(QLabel("Editar"), 0, 2)
        for category in range(10):
            name = save_tool.PERF_CATEGORY_NAMES[category]
            level = float(car["levels"][category])
            flags = car["perf_flags"]
            if catalog is not None:
                owned = level > 1e-6 or any(
                    flags[i] for i in catalog.category_ids[category]
                )
            else:
                owned = level > 1e-6
            grid.addWidget(QLabel(name), category + 1, 0)
            grid.addWidget(QLabel(f"{level:.2f}"), category + 1, 1)
            combo = QComboBox()
            if owned:
                self.owned_categories.add(category)
                combo.addItems(["0 - Sin pieza", "1 - Nivel 1", "2 - Nivel 2", "3 - Nivel 3"])
                initial = max(0, min(3, int(level + 0.5)))
                combo.setCurrentIndex(initial)
                self.initial[category] = initial
                combo.currentIndexChanged.connect(self.update_preview)
            else:
                combo.addItem("Bloqueada (no comprada)")
                combo.setEnabled(False)
            self.combos[category] = combo
            grid.addWidget(combo, category + 1, 2)
        layout.addWidget(box)

        buttons = QHBoxLayout()
        optimize = QPushButton("Optimizar ajuste fino (mantener piezas actuales)")
        optimize.setToolTip(
            "Ajusta automáticamente los cinco setups de dyno (muelles, "
            "amortiguadores, barras, altura, agarre, frenos, aerodinámica, "
            "N2O, relación final/marchas y curvas ECU/turbo) para cada modo. "
            "No sube ni agrega categorías de rendimiento ni toca partes visuales."
        )
        optimize.clicked.connect(self.optimize_tuning)
        buttons.addWidget(optimize)
        layout.addLayout(buttons)
        layout.addStretch(1)

        self.mode_combo.currentIndexChanged.connect(self.update_preview)
        self.update_preview()

    def flags_after_edits(self) -> bytearray:
        flags = bytearray(self.car["perf_flags"])
        if self.catalog is None:
            return flags
        for category, combo in self.combos.items():
            if category not in self.owned_categories:
                continue
            index = combo.currentIndex()
            if index != self.initial.get(category):
                flags = self.catalog.canonical_category_flags(flags, category, index)
        return flags

    def edits(self) -> dict[int, int]:
        result: dict[int, int] = {}
        for category in sorted(self.owned_categories):
            combo = self.combos[category]
            if combo.currentIndex() != self.initial.get(category):
                result[category] = combo.currentIndex()
        return result

    def optimize_tuning(self) -> None:
        if self.catalog is None:
            QMessageBox.warning(
                self, "Save Editor",
                "Falta GLOBAL/GLOBALB.BUN: no se pueden calcular los ajustes finos."
            )
            return
        flags = bytes(self.flags_after_edits())
        try:
            self.pending_tuning = [
                self.catalog.optimize_tuning_setup(
                    int(self.car["hash"]), flags, setup, mode
                )
                for mode, setup in enumerate(self.original_setups)
            ]
        except ValueError as error:
            QMessageBox.warning(self, "Save Editor", str(error))
            return
        for index, setup in enumerate(self.pending_tuning):
            changed = save_tool.tuning_custom_count(setup)
            state = "por defecto" if changed == 0 else f"{changed} cambios"
            self.mode_combo.setItemText(
                index, f"{save_tool.TUNING_MODE_NAMES[index]} ({state}, optimizado)"
            )
        self.update_preview()

    def tuning_changed(self) -> bool:
        return (self.pending_tuning is not None
                and self.pending_tuning != self.original_setups)

    def update_preview(self) -> None:
        mode = max(0, self.mode_combo.currentIndex())
        if self.pending_tuning is not None:
            setup = self.pending_tuning[mode]
        else:
            setup = self.car["tuning_setups"][mode]
        current_flags = self.car["perf_flags"]
        new_flags = self.flags_after_edits()
        if self.catalog is None:
            self.metrics_label.setText(format_metrics(None))
            return
        try:
            current_setup = self.car["tuning_setups"][mode]
            current = self.catalog.car_metrics(
                int(self.car["hash"]), current_flags, current_setup
            )
            if new_flags == current_flags and setup == current_setup:
                self.metrics_label.setText("Física actual: " + format_metrics(current))
            else:
                preview = self.catalog.car_metrics(
                    int(self.car["hash"]), new_flags, setup
                )
                self.metrics_label.setText(
                    "Física actual: " + format_metrics(current) +
                    "\n<br><b>Previsto:</b> " + format_metrics(preview)
                )
        except ValueError as error:
            self.metrics_label.setText(f"Sin métricas: {error}")


class SaveEditor(QWidget):
    def __init__(self, initial: str) -> None:
        super().__init__()
        self.setWindowTitle("NFSU2 Save Editor")
        self.resize(900, 760)
        self.catalog: save_tool.PerformanceCatalog | None = None
        self.car_tabs: list[CarTab] = []
        self._suppress_auto_backup = False
        self.original_bank = 0
        self.original_mode = "prompt"
        layout = QVBoxLayout(self)

        path_row = QHBoxLayout()
        self.path_edit = QLineEdit(initial)
        browse_file = QPushButton("Archivo…")
        browse_dir = QPushButton("Carpeta…")
        refresh = QPushButton("Refrescar")
        path_row.addWidget(QLabel("Perfil:"))
        path_row.addWidget(self.path_edit, 1)
        path_row.addWidget(browse_file)
        path_row.addWidget(browse_dir)
        path_row.addWidget(refresh)
        layout.addLayout(path_row)

        self.tabs = QTabWidget()
        layout.addWidget(self.tabs, 1)

        self.profile_tab = QWidget()
        profile_layout = QVBoxLayout(self.profile_tab)
        form = QFormLayout()
        self.name_label = QLabel("-")
        self.checks_label = QLabel("-")
        self.mods_label = QLabel("-")
        self.modified_label = QLabel("-")
        self.bank_spin = QSpinBox()
        self.bank_spin.setRange(0, 999_999_999)
        self.mode_combo = QComboBox()
        self.mode_combo.addItems(["prompt", "autosave", "off"])
        self.strip_check = QCheckBox("Quitar autos de mods (tipos inexistentes)")
        self.sidecars_check = QCheckBox("Limpiar sidecars de mods (MODPARTS/BF)")
        form.addRow("Nombre:", self.name_label)
        form.addRow("Archivo modificado:", self.modified_label)
        form.addRow("Checksums:", self.checks_label)
        form.addRow("Autos de mods:", self.mods_label)
        form.addRow("Banco:", self.bank_spin)
        form.addRow("Modo de guardado:", self.mode_combo)
        form.addRow("", self.strip_check)
        form.addRow("", self.sidecars_check)
        profile_layout.addLayout(form)
        profile_layout.addStretch(1)

        action_row = QHBoxLayout()
        self.apply_button = QPushButton("Aplicar cambios (hace backup)")
        self.backup_button = QPushButton("Crear backup ahora")
        self.backup_button.setToolTip("Copia el perfil activo y GARAGE.DAT con fecha/hora actual.")
        self.restore_button = QPushButton("Restaurar backup anterior")
        self.restore_button.setToolTip(
            "Reemplaza el perfil activo por la copia de seguridad más reciente. "
            "Si el juego guardó después de esa copia, primero usá Refrescar para "
            "ver el archivo activo."
        )
        action_row.addWidget(self.apply_button)
        action_row.addWidget(self.backup_button)
        action_row.addWidget(self.restore_button)
        layout.addLayout(action_row)

        self.output = QTextEdit()
        self.output.setReadOnly(True)
        self.output.setMaximumHeight(140)
        layout.addWidget(self.output)

        browse_file.clicked.connect(self.pick_file)
        browse_dir.clicked.connect(self.pick_dir)
        refresh.clicked.connect(self.refresh)
        self.apply_button.clicked.connect(self.apply)
        self.backup_button.clicked.connect(self.create_backup)
        self.restore_button.clicked.connect(self.restore_backup)
        self.path_edit.returnPressed.connect(self.refresh)
        self.refresh()

    def current_path(self) -> str:
        return self.path_edit.text().strip()

    def pick_file(self) -> None:
        start = self.current_path() or str(Path.home())
        path, _ = QFileDialog.getOpenFileName(self, "Abrir perfil", start)
        if path:
            self.path_edit.setText(path)
            self.refresh()

    def pick_dir(self) -> None:
        start = self.current_path() or str(Path.home())
        path = QFileDialog.getExistingDirectory(self, "Abrir carpeta de perfil", start)
        if path:
            self.path_edit.setText(path)
            self.refresh()

    def refresh(self) -> None:
        self.car_tabs.clear()
        self.tabs.clear()
        raw = self.current_path()
        if not raw:
            self.name_label.setText("-")
            self.checks_label.setText("-")
            self.mods_label.setText("-")
            self.modified_label.setText("-")
            self.output.setPlainText("Elegí un perfil o una carpeta de perfil.")
            self.tabs.addTab(self.profile_tab, "Perfil")
            return
        try:
            path = save_tool.resolve_profile(Path(raw))
            created_backup = None
            if not self._suppress_auto_backup:
                created_backup = save_tool.ensure_game_backup(path)
            self._suppress_auto_backup = False
            data, garage_path, garage_data = save_tool.load_profile_and_garage(path)
        except (SystemExit, OSError) as error:
            self.output.setPlainText(str(error))
            return
        self.name_label.setText(save_tool.profile_name(data))
        modified = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(path.stat().st_mtime))
        self.modified_label.setText(f"{modified} ({path.name})")
        self.checks_label.setText("OK" if save_tool.sealed_right(data) else "desfasados (se corrigen al aplicar)")
        self.mods_label.setText(str(save_tool.count_mod_cars_in_profile(data)))
        self.original_bank = save_tool.u32(data, save_tool.MONEY)
        self.bank_spin.setValue(self.original_bank)
        self.original_mode = save_tool.save_mode(data)
        index = self.mode_combo.findText(self.original_mode)
        if index >= 0:
            self.mode_combo.setCurrentIndex(index)
        self.catalog = save_tool.PerformanceCatalog.find_for_profile(path)
        cars = save_tool.owned_cars(data, garage_data)
        for car in cars:
            tab = CarTab(self, car, self.catalog)
            self.car_tabs.append(tab)
            self.tabs.addTab(tab, f"{car['car_id']} · {car['name']}")
        self.tabs.addTab(self.profile_tab, "Perfil")
        if not cars:
            self.output.setPlainText("Este perfil no tiene autos propios y desbloqueados.")
        elif self.catalog is None:
            self.output.setPlainText(
                "Perfil cargado. No se encontró GLOBAL/GLOBALB.BUN: las métricas de "
                "física y la edición de categorías necesitan los datos del juego."
            )
        else:
            backup_note = ""
            if created_backup is not None and created_backup[0] is not None:
                backup_note = f"\nBackup automático: {created_backup[0]}"
            self.output.setPlainText(
                f"Perfil: {path}\nDatos de física: {self.catalog.path}{backup_note}\n"
                "Elegí un auto, ajustá solo categorías compradas y presioná Aplicar."
            )

    def apply(self) -> None:
        raw = self.current_path()
        if not raw:
            QMessageBox.warning(self, "Save Editor", "Elegí un perfil primero.")
            return
        args = [sys.executable, str(CLI), "repair", raw,
                "--set-bank", str(self.bank_spin.value()),
                "--set-save-mode", self.mode_combo.currentText()]
        if self.catalog is not None:
            game_root = self.catalog.path.parent.parent
            args.extend(["--game-root", str(game_root)])
        if self.strip_check.isChecked():
            args.append("--strip-mod-cars")
        if self.sidecars_check.isChecked():
            args.append("--clean-sidecars")
        for tab in self.car_tabs:
            car_id = str(tab.car["car_id"])
            for category, level in tab.edits().items():
                args.extend(["--set-level", f"{car_id}:{category}={level}"])
            if tab.tuning_changed():
                args.extend(["--optimize-tuning-car", car_id])
        result = subprocess.run(args, text=True, capture_output=True)
        text = (result.stdout + result.stderr).strip()
        self.output.setPlainText(text)
        if result.returncode != 0:
            QMessageBox.warning(self, "Save Editor", text or "No se pudo aplicar el cambio.")
        else:
            if "nothing to change" in text:
                QMessageBox.information(self, "Save Editor", "No había cambios para aplicar.")
            else:
                QMessageBox.information(self, "Save Editor", "Cambios aplicados. Se creó un backup.")
        self._suppress_auto_backup = True
        self.refresh()

    def create_backup(self) -> None:
        raw = self.current_path()
        if not raw:
            QMessageBox.warning(self, "Save Editor", "Elegí un perfil primero.")
            return
        try:
            path = save_tool.resolve_profile(Path(raw))
            profile_backup, garage_backup = save_tool.backup_pair(path)
        except (SystemExit, OSError) as error:
            QMessageBox.warning(self, "Save Editor", str(error))
            return
        text = f"Backup creado: {profile_backup}"
        if garage_backup is not None:
            text += f"\nBackup creado: {garage_backup}"
        self.output.setPlainText(text)
        QMessageBox.information(self, "Save Editor", text)

    def restore_backup(self) -> None:
        raw = self.current_path()
        if not raw:
            QMessageBox.warning(self, "Save Editor", "Elegí un perfil primero.")
            return
        try:
            path = save_tool.resolve_profile(Path(raw))
        except SystemExit as error:
            QMessageBox.warning(self, "Save Editor", str(error))
            return
        backup = save_tool.latest_backup(path)
        if backup is None:
            QMessageBox.warning(self, "Save Editor", "No hay backups para este perfil.")
            return
        answer = QMessageBox.question(
            self, "Save Editor",
            f"¿Restaurar la copia {backup.name}?"
            "\nEsto reemplaza el perfil activo por esa copia y guarda un backup "
            "del estado actual. Si el juego guardó después de esa copia, esos "
            "cambios no estarán en el perfil activo.",
        )
        if answer != QMessageBox.StandardButton.Yes:
            return
        src, gsrc = save_tool.restore_latest_backup(path)
        if src is None:
            QMessageBox.warning(self, "Save Editor", "No hay backups para este perfil.")
            return
        text = f"Restaurado: {path} <- {src}"
        if gsrc is not None:
            text += f"\nRestaurado: GARAGE.DAT <- {gsrc}"
        self.output.setPlainText(text)
        QMessageBox.information(self, "Save Editor", "Backup restaurado.")
        self._suppress_auto_backup = True
        self.refresh()


def main() -> int:
    parser = argparse.ArgumentParser(description="NFSU2 Save Editor GUI")
    parser.add_argument("profile", nargs="?", default=None)
    args = parser.parse_args()
    app = QApplication(sys.argv)
    window = SaveEditor(args.profile or default_profile())
    window.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
