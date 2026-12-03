#!/usr/bin/env python3
"""Install the udev rule that lets adb reach a Meta Quest over USB on Linux.

Usage:
    python3 scripts/setup_android_udev_linux.py [--dry-run] [--group plugdev]

Re-runs itself through sudo when not root. See doc/android.md "Toolchain".
"""

import argparse
import grp
import os
import pwd
import subprocess
import sys
from pathlib import Path

RULES_PATH = Path("/etc/udev/rules.d/51-android.rules")

# USB vendor ids of the devices erhe deploys to.
VENDORS = {
    "2833": "Meta Quest (Oculus VR)",
}


def make_rules(group: str) -> str:
    lines = ["# adb access to Android devices; written by erhe scripts/setup_android_udev_linux.py"]
    for vendor_id, name in VENDORS.items():
        lines.append(f"# {name}")
        lines.append(f'SUBSYSTEM=="usb", ATTR{{idVendor}}=="{vendor_id}", MODE="0660", GROUP="{group}"')
    return "\n".join(lines) + "\n"


def invoking_user() -> str:
    return os.environ.get("SUDO_USER") or pwd.getpwuid(os.getuid()).pw_name


def user_in_group(user: str, group: str) -> bool:
    try:
        group_entry = grp.getgrnam(group)
    except KeyError:
        return False
    if user in group_entry.gr_mem:
        return True
    return pwd.getpwnam(user).pw_gid == group_entry.gr_gid


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dry-run", action="store_true", help="print the rules and the actions, change nothing")
    parser.add_argument("--group", default="plugdev", help="group given access to the device (default plugdev)")
    args = parser.parse_args()

    if not sys.platform.startswith("linux"):
        print("ERROR: udev rules exist only on Linux.", file=sys.stderr)
        return 1

    rules = make_rules(args.group)
    user = invoking_user()

    try:
        grp.getgrnam(args.group)
    except KeyError:
        print(f"ERROR: group '{args.group}' does not exist; create it or pass --group.", file=sys.stderr)
        return 1

    current = RULES_PATH.read_text() if RULES_PATH.exists() else None
    if args.dry_run:
        print(f"{RULES_PATH} would contain:\n{rules}")
        print("unchanged" if current == rules else "would be written, then udev rules reloaded and USB devices re-triggered")
    else:
        if os.geteuid() != 0:
            print("Re-running through sudo to write the udev rule...")
            os.execvp("sudo", ["sudo", sys.executable, os.path.abspath(__file__), *sys.argv[1:]])
        if current == rules:
            print(f"{RULES_PATH} is up to date.")
        else:
            if current is not None:
                print(f"Replacing the existing {RULES_PATH}.")
            RULES_PATH.write_text(rules)
            RULES_PATH.chmod(0o644)
            print(f"Wrote {RULES_PATH}.")
        subprocess.run(["udevadm", "control", "--reload-rules"], check=True)
        subprocess.run(["udevadm", "trigger", "--subsystem-match=usb", "--action=add"], check=True)
        print("Reloaded udev rules and re-triggered USB devices.")

    if user_in_group(user, args.group):
        print(f"User '{user}' is in group '{args.group}'.")
    else:
        print(f"User '{user}' is NOT in group '{args.group}': run "
              f"'sudo usermod -aG {args.group} {user}' and log in again.")
    print("If adb still lists the headset as 'no permissions', replug it and run 'adb kill-server'.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
