#!/usr/bin/env python3
"""Run the CI ctest invocation and tee its output to a file, line by line.

ctest's own --output-log is written when ctest exits, so a run that is cut
off (a step timeout, a dead runner) leaves that file empty. This wrapper
streams ctest's stdout to the console and to <results_dir>/<build_dir>.log,
flushing every line, so the file names the tests that had finished when the
run was cut off. Exits with ctest's exit code.

Usage: ci_run_tests.py [--label <regex>] <build_dir> <config> <results_dir> [<name>]

<name> is the stem of the two output files (default: <build_dir>), for a
matrix entry that builds in the same directory as another one, such as the
sanitizer entry.

Without --label the run leaves out the tests labeled "gpu" (they bring up a
graphics Device) and "editor" (they drive a running editor): the default for
a runner without a GPU. --label runs only the tests whose label matches the
regex instead, which is how the GPU test job runs "gpu" on a software Vulkan.

A ctest test is a whole gtest binary or a shard of one (doc/testing.md
"Suites") that writes its cases to <build_dir>/test_case_results/<test>.xml.
After the run each such test in the JUnit file is replaced by its cases, so
the file reports case by case. A test that failed without a failed case of its
own (a crash, a timeout, a sanitizer report at exit) keeps its own entry.
"""

import os
import pathlib
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET


def read_cases(path: pathlib.Path, test_name: str) -> list[ET.Element]:
    """The cases of one gtest results file as ctest JUnit testcase elements."""
    cases: list[ET.Element] = []
    for source in ET.parse(path).getroot().iter("testcase"):
        case = ET.Element("testcase", {
            "name":      f"{source.get('classname')}.{source.get('name')}",
            "classname": test_name,
            "time":      source.get("time", "0"),
            "status":    "run",
        })
        failures = source.findall("failure")
        if failures:
            case.set("status", "fail")
            ET.SubElement(case, "failure", {"message": "Failed"})
            ET.SubElement(case, "system-out").text = "\n\n".join(failure.text or "" for failure in failures)
        elif source.get("status") == "notrun":
            case.set("status", "disabled")
            ET.SubElement(case, "skipped", {"message": "Disabled"})
        elif source.get("result") == "skipped":
            ET.SubElement(case, "skipped", {"message": "Skipped"})
        cases.append(case)
    return cases


def expand_cases(junit_path: pathlib.Path, case_dir: pathlib.Path) -> None:
    tree = ET.parse(junit_path)
    suite = tree.getroot()
    for test in suite.findall("testcase"):
        path = case_dir / f"{test.get('name')}.xml"
        if not path.is_file():
            continue
        try:
            cases = read_cases(path, test.get("name", ""))
        except ET.ParseError as error:
            # A binary that died while writing: its ctest entry says so.
            print(f"Malformed case results {path}: {error}", flush=True)
            continue
        position = list(suite).index(test)
        test_failed = test.find("failure") is not None
        if (not test_failed) or any(case.find("failure") is not None for case in cases):
            suite.remove(test)
        else:
            position += 1
        for offset, case in enumerate(cases):
            suite.insert(position + offset, case)
    cases = suite.findall("testcase")
    suite.set("tests", str(len(cases)))
    suite.set("failures", str(sum(case.find("failure") is not None for case in cases)))
    suite.set("skipped", str(sum(case.find("skipped") is not None for case in cases)))
    suite.set("disabled", str(sum(case.get("status") == "disabled" for case in cases)))
    tree.write(junit_path, encoding="utf-8", xml_declaration=True)


def main(argv: list[str]) -> int:
    label = None
    if (len(argv) >= 3) and (argv[1] == "--label"):
        label = argv[2]
        argv = [argv[0]] + argv[3:]
    if len(argv) not in (4, 5):
        print(__doc__, file=sys.stderr)
        return 2
    build_dir = argv[1]
    config = argv[2]
    results_dir = pathlib.Path(argv[3])
    name = argv[4] if len(argv) == 5 else build_dir
    results_dir.mkdir(parents=True, exist_ok=True)
    log_path = results_dir / f"{name}.log"
    junit_path = results_dir / f"{name}.xml"

    # A case results file of an earlier run must not stand in for this run's.
    case_dir = pathlib.Path(build_dir) / "test_case_results"
    shutil.rmtree(case_dir, ignore_errors=True)
    junit_path.unlink(missing_ok=True)

    command = [
        "ctest",
        "--test-dir", build_dir,
        "--build-config", config,
        *(["--label-regex", label] if label is not None else ["--label-exclude", "gpu|editor"]),
        "--output-on-failure",
        "--parallel", str(os.cpu_count() or 1),
        "--timeout", "120",
        "--output-junit", str(junit_path),
    ]
    print(" ".join(command), flush=True)
    with log_path.open("w", encoding="utf-8") as log:
        process = subprocess.Popen(
            command,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        assert process.stdout is not None
        for line in process.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
            log.write(line)
            log.flush()
        exit_code = process.wait()
    if junit_path.is_file():
        expand_cases(junit_path, case_dir)
    return exit_code


if __name__ == "__main__":
    sys.exit(main(sys.argv))
