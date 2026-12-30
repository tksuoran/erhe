"""Install a per-user launcher for the unpacked Linux game."""
import os
from pathlib import Path


def main():
    directory = Path(__file__).resolve().parent
    executable = (directory / "power_deluxe").resolve(strict=True)
    icon = (directory / "res/power_deluxe/icon.png").resolve(strict=True)
    applications = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / "applications"
    applications.mkdir(parents=True, exist_ok=True)

    # Exec has its own quoting rules inside the desktop entry's string escaping.
    command = "".join("\\" + c if c in '\\"$`' else c for c in str(executable))
    command = command.replace("%", "%%").replace("\\", "\\\\")
    icon_path = str(icon).replace("\\", "\\\\")
    (applications / "power_deluxe.desktop").write_text(
        f"""[Desktop Entry]
Type=Application
Name=Power Deluxe
Exec="{command}"
Icon={icon_path}
Categories=Game;StrategyGame;
""", encoding="utf-8"
    )


if __name__ == "__main__":
    main()
