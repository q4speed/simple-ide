#!/usr/bin/env python3
"""Export the approved icon. Requires Pillow; ICNS export also requires macOS iconutil."""
from pathlib import Path
import shutil
import subprocess
import tempfile
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ICONS = ROOT / "resources" / "icons"
SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 128, 256, 512, 1024)


def main():
    source = Image.open(ICONS / "source.png").convert("RGBA")
    if source.width != source.height:
        raise ValueError("Icon source must be square")
    output = ICONS / "png"
    output.mkdir(parents=True, exist_ok=True)
    for size in SIZES:
        source.resize((size, size), Image.Resampling.LANCZOS).save(output / f"{size}.png")
    master = Image.open(output / "1024.png")
    master.save(ICONS / "simple-ide.png")
    master.save(ICONS / "simple-ide.ico", format="ICO",
                sizes=[(size, size) for size in (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)])
    iconutil = shutil.which("iconutil")
    if iconutil:
        with tempfile.TemporaryDirectory(prefix="simple-ide-icons-") as temp:
            iconset = Path(temp) / "simple-ide.iconset"
            iconset.mkdir()
            for size in (16, 32, 128, 256, 512):
                for scale in (1, 2):
                    suffix = "@2x" if scale == 2 else ""
                    shutil.copyfile(output / f"{size * scale}.png",
                                    iconset / f"icon_{size}x{size}{suffix}.png")
            subprocess.run([iconutil, "-c", "icns", str(iconset),
                            "-o", str(ICONS / "simple-ide.icns")], check=True)
    else:
        print("ICNS unchanged: run this tool on macOS to regenerate it with iconutil.")
    print("Exported PNG sizes:", ", ".join(map(str, SIZES)), "and multi-resolution ICO.")


if __name__ == "__main__":
    main()
