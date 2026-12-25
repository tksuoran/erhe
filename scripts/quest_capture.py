"""Saves an image of what the Quest shows for each "Headset capture" request of the editor (doc/editor/tools.md).

Usage: quest_capture.py [output directory]. Runs until the app ends or Ctrl+C.
"""
import re
import subprocess
import sys
from pathlib import Path

import quest_bench

REQUEST = re.compile(r"Headset capture (\d+): ")


def main() -> int:
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else "logs")
    directory.mkdir(parents=True, exist_ok=True)
    adb = quest_bench.adb_path()
    pid = quest_bench.adb_shell(f"pidof {quest_bench.PKG}").stdout.strip()
    if not pid:
        print("the editor is not running on the Quest")
        return 1
    print(f"waiting for capture requests of pid {pid}", flush=True)
    # -T 1: only what is logged from now on
    log = subprocess.Popen([adb, "logcat", "-T", "1", "--pid", pid, "-s", "erhe"], stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace")
    try:
        for line in log.stdout:
            request = REQUEST.search(line)
            if request is None:
                continue
            path = directory / f"headset_capture_{pid}_{request.group(1)}.png"
            image = subprocess.run([adb, "exec-out", "screencap", "-p"], stdout=subprocess.PIPE, timeout=30).stdout
            path.write_bytes(image)
            print(f"{path} ({len(image)} bytes)", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        log.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
