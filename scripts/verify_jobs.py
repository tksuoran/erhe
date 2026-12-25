"""The --cwd and --jobs options of a verify script (doc/testing.md "Verify scripts").

The script lists its groups of checks in the order of its full run, each as (name, function, *arguments):

    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if verify_jobs.is_parent(args):
        return verify_jobs.run_jobs(args, "terrain")
    verify_jobs.enter_working_directory(args, prepared_asset_verify)
    ...
    groups = verify_jobs.select_groups(args, groups)
    verify_jobs.run_groups("terrain", groups, run_group, prepared_asset_verify.REPO_ROOT)
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import erhe_mcp  # noqa: E402

JOB_WINDOW_SIZE = (1536, 960)


def add_arguments(parser):
    parser.add_argument("--cwd", default=None, help="working directory of the editor: its config/, res/ and logs/ (default: the repository root)")
    parser.add_argument("--jobs", type=int, default=1, help="run the groups in this many editors side by side, each in a working directory of its own (doc/testing.md \"Verify scripts\")")
    parser.add_argument("--job", default=None, help=argparse.SUPPRESS)  # "<index>/<count>": set by --jobs for its child runs
    parser.add_argument("--group-seconds", default=None, help=argparse.SUPPRESS)  # the file --jobs divides the groups by


def is_parent(args):
    """Whether this run only starts the jobs and gathers their results."""
    return (args.jobs > 1) and (args.job is None)


def enter_working_directory(args, verify_module):
    """The editor reads config/ and res/ and writes logs/ under --cwd."""
    if args.cwd is not None:
        args.editor = os.path.join(editor_build.REPO_ROOT, args.editor)
        verify_module.REPO_ROOT = os.path.realpath(args.cwd)
        verify_module.LOG_PATH = editor_build.log_path(verify_module.REPO_ROOT)


def group_seconds_file(script_name):
    """The seconds each group took in the last run, by group name: what --jobs divides the groups by."""
    return os.path.join("logs", f"{script_name}_group_seconds.json")


def read_group_seconds(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def write_group_seconds(path, group_seconds):
    """Adds the measured groups to the file; groups this run left out keep their value."""
    merged = read_group_seconds(path)
    merged.update(group_seconds)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(merged, f, indent=1, sort_keys=True)


def job_ranges(names, seconds, job_count):
    """Consecutive ranges [first, end) of the groups, one per job, of about equal time: a job runs its groups in the
    order of the full run, so a group meets the state the groups before it leave, as in the full run. A group without
    a measured time counts as the mean of the measured ones."""
    known = [seconds[name] for name in names if name in seconds]
    mean = (sum(known) / len(known)) if known else 1.0
    weights = [seconds.get(name, mean) for name in names]
    total = sum(weights)
    ranges = []
    first = 0
    passed = 0.0
    for job in range(job_count):
        end = first
        target = total * (job + 1) / job_count
        while (end < len(names)) and ((job == job_count - 1) or (passed + 0.5 * weights[end] < target)):
            passed += weights[end]
            end += 1
        ranges.append((first, end))
        first = end
    return ranges


def lighten_graphics_presets(config_directory):
    """One shadow mapped light per light type and no MSAA in every graphics preset of the directory, the other lights
    unshadowed. An editor at the Medium preset holds 2.7 GB of GPU memory, half of it shadow maps; like this the jobs
    fit side by side (1.7 GB each)."""
    path = os.path.join(config_directory, "graphics_presets.json")
    with open(path, "r", encoding="utf-8") as f:
        document = json.load(f)
    for presets in (value for value in document.values() if isinstance(value, list)):
        for preset in presets:
            for kind in ("directional", "spot", "point"):
                shadowed = preset.get(f"{kind}_shadow_light_count", 0)
                if shadowed > 1:
                    preset[f"{kind}_unshadowed_light_count"] = preset.get(f"{kind}_unshadowed_light_count", 0) + shadowed - 1
                    preset[f"{kind}_shadow_light_count"] = 1
            # The editors share one GPU, which serves their frames in turn: without MSAA a frame takes less of it.
            preset["msaa_sample_count"] = int(os.environ.get("ERHE_VERIFY_JOB_MSAA", "1"))
    with open(path, "w", encoding="utf-8") as f:
        json.dump(document, f, indent=4)


def get_job(args):
    """(index, count) of this run among the jobs; (0, 1) without --jobs."""
    if args.job is None:
        return 0, 1
    index, count = args.job.split("/")
    return int(index), int(count)


def is_last_job(args):
    index, count = get_job(args)
    return index == count - 1


def select_groups(args, groups):
    """The consecutive range of the groups this run's job has; all of them without --jobs."""
    index, count = get_job(args)
    if count == 1:
        return groups
    first, end = job_ranges([group[0] for group in groups], read_group_seconds(args.group_seconds), count)[index]
    return groups[first:end]


class Out_of_gpu_memory(Exception):
    """Raised by run_groups' run when the editor ended because a GPU allocation failed."""


def run_groups(script_name, groups, run, working_directory, relaunch=None):
    """Calls run(name, function, *arguments) for each group, writes the seconds each took and returns the names of the
    groups that ran again. With relaunch, a group whose run raises Out_of_gpu_memory runs once more, alone in the editor
    relaunch() started; the groups after it then run in that editor. A second one in the same group ends the run."""
    group_seconds = {}
    rerun = []
    try:
        for index, (name, function, *arguments) in enumerate(groups):
            start = time.monotonic()
            try:
                run(name, function, *arguments)
            except Out_of_gpu_memory as error:
                if relaunch is None:
                    raise
                print(f"RERUN: group {name} ran out of GPU memory and runs again alone in a new editor ({error})", flush=True)
                rerun.append(name)
                relaunch()
                start = time.monotonic()
                try:
                    run(name, function, *arguments)
                except Out_of_gpu_memory as second:
                    not_run = [group[0] for group in groups[index + 1:]]
                    raise Out_of_gpu_memory(f"group {name} ran out of GPU memory alone in a new editor too ({second}); groups not run: {not_run}") from second
            group_seconds[name] = round(time.monotonic() - start, 1)
    finally:
        write_group_seconds(os.path.join(working_directory, group_seconds_file(script_name)), group_seconds)
    return rerun


def make_job_directory(root, directory):
    """A working directory of its own for one editor: the config/ of root copied, res/ and the shader caches linked."""
    shutil.copytree(os.path.join(root, "config"), os.path.join(directory, "config"))
    os.makedirs(os.path.join(directory, "logs"))
    lighten_graphics_presets(os.path.join(directory, "config", "editor"))
    window_path = os.path.join(directory, "config", "editor", "window.json")
    with open(window_path, "r", encoding="utf-8") as f:
        window = json.load(f)
    window["size"] = list(JOB_WINDOW_SIZE)  # fewer pixels a frame for the shared GPU
    with open(window_path, "w", encoding="utf-8") as f:
        json.dump(window, f, indent=4)
    for name in ("res", "spirv_cache", "pipeline_cache"):
        if os.path.exists(os.path.join(root, name)):
            editor_build.link(os.path.join(root, name), os.path.join(directory, name))


def get_job_arguments():
    """This run's arguments without the ones run_jobs() sets itself."""
    arguments = []
    skip = False
    for argument in sys.argv[1:]:
        if skip:
            skip = False
        elif argument in ("--jobs", "--cwd", "--editor"):
            skip = True
        elif not argument.startswith(("--jobs=", "--cwd=", "--editor=")):
            arguments.append(argument)
    return arguments


def run_jobs(args, script_name, merged_files=(), *, keep_directories=False):
    """--jobs: runs the calling script once per job, side by side. Each run has an editor and a working directory of its
    own and runs one consecutive range of the groups. merged_files are further JSON objects under the working directory,
    by group name like the seconds, that the jobs' runs add to."""
    root = os.path.abspath(args.cwd) if args.cwd is not None else editor_build.REPO_ROOT
    editor_path = os.path.join(editor_build.REPO_ROOT, args.editor)
    script_path = os.path.abspath(sys.argv[0])
    seconds_file = group_seconds_file(script_name)
    base = tempfile.mkdtemp(prefix=f"{script_name}_jobs_")
    start = time.monotonic()
    runs = []
    passed = 0
    failed = 0
    exit_codes = []
    try:
        seconds_snapshot = os.path.join(base, "group_seconds.json")
        write_group_seconds(seconds_snapshot, read_group_seconds(os.path.join(root, seconds_file)))
        for job in range(args.jobs):
            directory = os.path.join(base, f"job_{job}")
            make_job_directory(root, directory)
            output = open(os.path.join(base, f"job_{job}.txt"), "w+", encoding="utf-8")
            process = subprocess.Popen([sys.executable, script_path, *get_job_arguments(), "--editor", editor_path, "--cwd", directory,
                                        "--job", f"{job}/{args.jobs}", "--group-seconds", seconds_snapshot],
                                       stdout=output, stderr=subprocess.STDOUT)
            runs.append((directory, output, process))
        for directory, output, process in runs:
            exit_codes.append(process.wait())
            output.seek(0)
            for line in output:
                check_line = line.lstrip()
                if check_line.startswith(("PASS: ", "[PASS] ")):
                    passed += 1
                elif check_line.startswith(("FAIL: ", "[FAIL] ")):
                    failed += 1
                elif check_line.startswith("[SKIP] "):
                    erhe_mcp.SKIPS.append(check_line.split(": ", 1)[0].removeprefix("[SKIP] "))
                elif ("checks passed" in line) or line.startswith("Not checked, ") or line.startswith("checks="):
                    continue  # the run's own count; the sum is printed below
                print(line, end="")
            output.close()
            for name in (seconds_file, *merged_files):
                write_group_seconds(os.path.join(root, name), read_group_seconds(os.path.join(directory, name)))
            # The images the groups wrote under their working directory's logs/.
            for name in os.listdir(os.path.join(directory, "logs")):
                if name.endswith(".png"):
                    os.makedirs(os.path.join(root, "logs"), exist_ok=True)
                    shutil.copyfile(os.path.join(directory, "logs", name), os.path.join(root, "logs", name))
    finally:
        for _, _, process in runs:
            if process.poll() is None:
                process.terminate()
        if keep_directories or (os.environ.get("ERHE_VERIFY_KEEP_JOBS") == "1"):
            print(f"job directories kept in {base}")
        else:
            shutil.rmtree(base, ignore_errors=True)
    print(f"\n{passed}/{passed + failed} checks passed, {failed} failed in {time.monotonic() - start:.0f} s ({args.jobs} jobs, exit codes {exit_codes})")
    return 1 if (failed or any(exit_codes)) else 0
