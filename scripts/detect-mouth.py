# SPDX-License-Identifier: GPL-2.0-or-later
"""Compatibility entrypoint; detection logic lives in detector/detect.py."""
import runpy
from pathlib import Path

runpy.run_path(str(Path(__file__).resolve().parents[1] / "detector" / "detect.py"), run_name="__main__")
