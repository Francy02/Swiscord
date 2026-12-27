#!/usr/bin/env python3
"""Puts what was built in a zip with the layout of the microSD card."""
import re
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
START = "atmosphere/contents/5600000000000000/"
MODULE = "atmosphere/contents/5600000000000001/"
version = re.search(r"project\(swiscord VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text())[1]

files = {
    START + "exefs.nsp": BUILD / "starter.nsp",
    MODULE + "exefs.nsp": BUILD / "sysmodule.nsp",
    START + "toolbox.json": ROOT / "sysmodule/toolbox.json",
    "switch/.overlays/swiscord.ovl": BUILD / "swiscord.ovl",
    "config/ultrahand/assets/notifications/swiscord.rgba": ROOT / "ui/assets/swiscord.rgba",
    "optional-home-button/atmosphere/contents/0100000000001042/exefs.nsp": BUILD / "swiscord_home.nsp",
    "config/swiscord/licenses/LICENSE.txt": ROOT / "LICENSE",
    "config/swiscord/licenses/THIRD_PARTY_NOTICES.md": ROOT / "THIRD_PARTY_NOTICES.md",
}
missing = [str(path) for path in files.values() if not path.is_file()]
if missing:
    raise SystemExit(f"Build it first, missing: {missing}")

target = BUILD / f"swiscord-{version}.zip"
with ZipFile(target, "w", ZIP_DEFLATED) as archive:
    for name, path in files.items():
        archive.write(path, name)
    archive.writestr(START + "flags/boot2.flag", b"")  # start with the console
print(f"{target} ({target.stat().st_size // 1024} KB)")
