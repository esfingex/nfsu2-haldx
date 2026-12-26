#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Simple desktop UI for tools/save_tool.py (PySide6)."""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QComboBox,
    QFileDialog,
    QFormLayout,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QSpinBox,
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


class SaveEditor(QWidget):
    def __init__(self, initial: str) -> None:
        super().__init__()
        self.setWindowTitle("NFSU2 Save Editor")
        self.resize(720, 520)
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

        form = QFormLayout()
        self.name_label = QLabel("-")
        self.checks_label = QLabel("-")
        self.mods_label = QLabel("-")
        self.cars_edit = QTextEdit()
        self.cars_edit.setReadOnly(True)
        self.cars_edit.setMaximumHeight(110)
        self.bank_spin = QSpinBox()
        self.bank_spin.setRange(0, 999_999_999)
        self.mode_combo = QComboBox()
        self.mode_combo.addItems(["prompt", "autosave", "off"])
        self.strip_check = QCheckBox("Quitar autos de mods (tipos inexistentes)")
        self.sidecars_check = QCheckBox("Limpiar sidecars de mods (MODPARTS/BF)")
        form.addRow("Nombre:", self.name_label)
        form.addRow("Checksums:", self.checks_label)
        form.addRow("Datos de mods:", self.mods_label)
        form.addRow("Autos:", self.cars_edit)
        form.addRow("Banco:", self.bank_spin)
        form.addRow("Modo de guardado:", self.mode_combo)
        form.addRow("", self.strip_check)
        form.addRow("", self.sidecars_check)
        layout.addLayout(form)

        apply_button = QPushButton("Aplicar cambios (hace backup)")
        layout.addWidget(apply_button)
        max_perf_button = QPushButton("Maximizar prestaciones (autos propios)")
        layout.addWidget(max_perf_button)
        self.output = QTextEdit()
        self.output.setReadOnly(True)
        layout.addWidget(self.output, 1)

        browse_file.clicked.connect(self.pick_file)
        browse_dir.clicked.connect(self.pick_dir)
        refresh.clicked.connect(self.refresh)
        apply_button.clicked.connect(self.apply)
        max_perf_button.clicked.connect(self.maximize_performance)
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
        raw = self.current_path()
        if not raw:
            self.name_label.setText("-")
            self.checks_label.setText("-")
            self.mods_label.setText("-")
            self.output.setPlainText("Elegí un perfil o una carpeta de perfil.")
            return
        try:
            path = save_tool.resolve_profile(Path(raw))
            data = path.read_bytes()
        except (SystemExit, OSError) as error:
            self.output.setPlainText(str(error))
            return
        shape = save_tool.profile_shape_ok(data)
        if shape:
            self.name_label.setText("-")
            self.checks_label.setText(f"inválido: {shape}")
            self.mods_label.setText("-")
            self.output.setPlainText(f"El archivo no tiene el formato esperado:\n{shape}")
            return
        self.name_label.setText(save_tool.profile_name(data))
        self.checks_label.setText("OK" if save_tool.sealed_right(data) else "desfasados (se corrigen al aplicar)")
        mod_cars = save_tool.count_mod_cars_in_profile(data)
        self.mods_label.setText(str(mod_cars))
        self.bank_spin.setValue(save_tool.u32(data, save_tool.MONEY))
        mode = save_tool.save_mode(data)
        index = self.mode_combo.findText(mode)
        if index >= 0:
            self.mode_combo.setCurrentIndex(index)
        lines = []
        for car in save_tool.profile_cars(data):
            state = "bloqueado" if car["locked"] else ("propio" if car["owned"] else "no propio")
            line = f"{car['section']}[{car['index']}]: {car['name']} ({car['parts']} partes, {state}"
            if car["section"] == "career":
                if car["perf_maxed"]:
                    line += ", rendimiento al máximo"
                else:
                    line += f", rendimiento {car['perf_installed']} piezas"
                    line += f", niveles {list(car['perf_levels'])}"
            lines.append(line + ")")
        self.cars_edit.setPlainText("\n".join(lines) if lines else "Sin autos guardados en este perfil.")
        self.output.setPlainText(f"Perfil: {path}\nSeleccioná los cambios y presioná Aplicar.")

    def apply(self) -> None:
        raw = self.current_path()
        if not raw:
            QMessageBox.warning(self, "Save Editor", "Elegí un perfil primero.")
            return
        args = [sys.executable, str(CLI), "repair", raw,
                "--set-bank", str(self.bank_spin.value()),
                "--set-save-mode", self.mode_combo.currentText()]
        if self.strip_check.isChecked():
            args.append("--strip-mod-cars")
        if self.sidecars_check.isChecked():
            args.append("--clean-sidecars")
        result = subprocess.run(args, text=True, capture_output=True)
        text = (result.stdout + result.stderr).strip()
        self.output.setPlainText(text)
        if result.returncode != 0:
            QMessageBox.warning(self, "Save Editor", text or "No se pudo aplicar el cambio.")
        else:
            QMessageBox.information(self, "Save Editor", "Cambios aplicados. Se creó un backup.")
        self.refresh()

    def maximize_performance(self) -> None:
        raw = self.current_path()
        if not raw:
            QMessageBox.warning(self, "Save Editor", "Elegí un perfil primero.")
            return
        result = subprocess.run(
            [sys.executable, str(CLI), "repair", raw, "--max-performance"],
            text=True, capture_output=True,
        )
        text = (result.stdout + result.stderr).strip()
        self.output.setPlainText(text)
        if result.returncode != 0:
            QMessageBox.warning(self, "Save Editor", text or "No se pudo maximizar el rendimiento.")
        else:
            QMessageBox.information(
                self, "Save Editor",
                "Prestaciones maximizadas en los autos propios. Se creó un backup.",
            )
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
