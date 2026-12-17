"""Short device-loss repro: launch the editor under the Crash Diagnostic Layer,
open one scene over MCP, wait for the editor to die (or not), then print
scripts/gpu_fault_report.py. Run from the repository root.

    py -3 scripts/device_loss_repro.py --editor build_ninja_win_vulkan/bin/editor.exe
        [--scene src/erhe/usd/test/data/authored.usda] [--wait 90] [--no-cdl]
        [--layer-settings <vk_layer_settings.txt>]

The layer settings file holds the Crash Diagnostic Layer options
(doc/agents/debugging.md "GPU faults"); without it the layer runs with its
defaults. The dumps land under ~/cdl, which is emptied first.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import time

import editor_build
from erhe_mcp import McpClient


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", required=True)
    parser.add_argument("--scene", default="src/erhe/usd/test/data/authored.usda")
    parser.add_argument("--wait", type=int, default=90, help="seconds to wait for a fault after the load")
    parser.add_argument("--no-cdl", action="store_true", help="do not enable the Crash Diagnostic Layer")
    parser.add_argument("--layer-settings", help="VK_LAYER_SETTINGS_PATH file for the layer")
    arguments = parser.parse_args()

    repo = os.getcwd()
    for directory in glob.glob(os.path.join(os.path.expanduser("~"), "cdl", "*")):
        shutil.rmtree(directory, ignore_errors=True)

    environment = editor_build.measurement_environment()
    if not arguments.no_cdl:
        environment["VK_LOADER_LAYERS_ENABLE"] = "VK_LAYER_LUNARG_crash_diagnostic"
        if arguments.layer_settings:
            environment["VK_LAYER_SETTINGS_PATH"] = os.path.abspath(arguments.layer_settings)
    process = None
    try:
        started = time.monotonic()
        process, port = editor_build.launch_editor(
            arguments.editor, working_directory=repo, environment=environment, timeout_s=120.0,
            mode_arguments=(),
        )
        print(f"editor ready after {time.monotonic() - started:.1f} s")
        try:
            result = McpClient(port).call("load_scene", {"path": arguments.scene})
            print("load_scene:", str(result)[:120])
        except (OSError, RuntimeError) as error:
            print(f"load_scene: {error}")
        loaded = time.monotonic()
        try:
            code = process.wait(timeout=arguments.wait)
            print(f"EDITOR EXITED {time.monotonic() - loaded:.1f} s after the load (exit {code})")
        except subprocess.TimeoutExpired:
            print(f"editor still alive {arguments.wait} s after the load")
    except RuntimeError as error:
        print(error, file=sys.stderr)
        return 2
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait()
        subprocess.run(
            [sys.executable, os.path.join("scripts", "gpu_fault_report.py"), "--log", editor_build.log_path(repo)],
            cwd=repo,
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
