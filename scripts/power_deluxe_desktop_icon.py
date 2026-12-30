"""Generate the desktop icons from the Android Play artwork. Requires Pillow."""
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "android-power_deluxe/app/src/main/res/drawable-nodpi/power_deluxe_play_icon.png"
ICONS = ROOT / "src/power_deluxe/icons"


if __name__ == "__main__":
    with Image.open(ART) as icon:
        icon.save(ICONS / "power_deluxe.ico")
        icon.save(ICONS / "power_deluxe.icns")
        icon.resize((256, 256), Image.Resampling.LANCZOS).save(ROOT / "res/power_deluxe/icon.png")
