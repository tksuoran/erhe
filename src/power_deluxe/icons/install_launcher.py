"""Install a per-user launcher for a Linux package or development build."""
import argparse
import os
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--development", type=Path, metavar="EXECUTABLE")
    args = parser.parse_args()
    directory = Path(__file__).resolve().parent
    if args.development:
        directory = directory.parents[2]
        executable = args.development.resolve(strict=True)
        app_id = "power_deluxe-dev"
        name = "Power Deluxe (Development)"
    else:
        executable = (directory / "power_deluxe").resolve(strict=True)
        app_id = "power_deluxe"
        name = "Power Deluxe"
    icon = (directory / "res/power_deluxe/icon.png").resolve(strict=True)
    applications = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / "applications"
    applications.mkdir(parents=True, exist_ok=True)

    # Exec has its own quoting rules inside the desktop entry's string escaping.
    command = "".join("\\" + c if c in '\\"$`' else c for c in str(executable))
    command = command.replace("%", "%%").replace("\\", "\\\\")
    icon_path = str(icon).replace("\\", "\\\\")
    working_directory = str(directory).replace("\\", "\\\\")
    (applications / f"{app_id}.desktop").write_text(
        f"""[Desktop Entry]
Type=Application
Name={name}
Path={working_directory}
Exec="{command}"
Icon={icon_path}
Categories=Game;StrategyGame;
""", encoding="utf-8"
    )


if __name__ == "__main__":
    main()
