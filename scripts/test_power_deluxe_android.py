#!/usr/bin/env python3
"""Tests of the parts of scripts/power_deluxe_android.py that need no device."""
import unittest
from unittest.mock import patch

import power_deluxe_android as tool

LISTING = "List of devices attached\n"


def line(pid, priority, tag, message):
    return f"12-26 15:35:17.861 {pid:5} {pid + 1:5} {priority} {tag:<8}: {message}"


START   = line(900, "I", "ActivityManager", "Start proc 100:com.neuresten.power_deluxe.dev/u0a1 for top-activity {x}")
DIED    = line(900, "I", "ActivityManager", "Process com.neuresten.power_deluxe.dev (pid 100) has died: fg TOP")
MAIN_END = line(100, "V", "SDL", "Finished main function")
HEADER  = line(100, "F", "erhe", "[15:35:17.861] [C] [erhe.graphics.context] The Vulkan device is refused, 2 reason(s):")
READY   = line(100, "I", "erhe", "[15:35:17.861] [I] [erhe.graphics.startup] The graphics device is ready: Vulkan 1.1.0")
REASONS = [line(100, "F", "erhe", f"[15:35:17.861] [C] [erhe.graphics.context]   - reason {i}") for i in (1, 2)]


def watch(pattern, lines):
    watcher = tool.Watcher(pattern)
    for entry in lines:
        watcher.feed(entry)
    return watcher


class Argument_test(unittest.TestCase):
    def test_bundle_requires_upload_key(self):
        arguments = tool.parse_arguments(["build", "--bundle", "--version-code", "101"])
        self.assertEqual(arguments.version_code, 101)
        with patch.object(tool.Path, "is_file", return_value=False):
            with self.assertRaisesRegex(tool.Tool_error, "keystore.properties"):
                tool.build(arguments)

    def test_arguments_with_white_space_are_refused(self):
        tool.check_program_arguments(["--frames", "10"])
        for argument in ("a b", "", "a\tb", " a"):
            with self.assertRaises(tool.Tool_error):
                tool.check_program_arguments([argument])

    def test_start_command_quotes_for_the_shell(self):
        self.assertNotIn("args", tool.make_start_command([]))
        self.assertTrue(tool.make_start_command(["--frames", "10"]).endswith("--es args '--frames 10'"))
        self.assertIn("';'", tool.make_start_command([";"]))

    def test_arguments_of_power_deluxe_follow_the_separator(self):
        arguments = tool.parse_arguments(["run", "--wait", "x", "--", "--frames", "10"])
        self.assertEqual(arguments.wait, "x")
        self.assertEqual(arguments.program_arguments, ["--frames", "10"])


class Device_test(unittest.TestCase):
    def test_the_only_device(self):
        self.assertEqual(tool.choose_device(LISTING + "AB\tdevice\n\n", None), "AB")

    def test_more_than_one_device_needs_a_choice(self):
        text = LISTING + "AB\tdevice\nCD\tunauthorized\n"
        with self.assertRaisesRegex(tool.Tool_error, "--device"):
            tool.choose_device(text, None)
        self.assertEqual(tool.choose_device(text, "AB"), "AB")
        with self.assertRaisesRegex(tool.Tool_error, "unauthorized: unlock"):
            tool.choose_device(text, "CD")
        with self.assertRaisesRegex(tool.Tool_error, "no device EF"):
            tool.choose_device(text, "EF")

    def test_no_device(self):
        with self.assertRaisesRegex(tool.Tool_error, "no device"):
            tool.choose_device(LISTING, None)


class Watcher_test(unittest.TestCase):
    def test_a_matching_line_of_the_started_process(self):
        other = line(55, "I", "erhe", "hello from another process")
        mine  = line(100, "I", "erhe", "hello")
        watcher = watch("hello", [other, START, mine])
        self.assertEqual((watcher.outcome, watcher.matched), ("matched", mine))

    def test_a_line_before_the_start_of_its_process_counts(self):
        mine = line(100, "I", "erhe", "hello")
        self.assertEqual(watch("hello", [mine, START]).matched, mine)

    def test_without_a_pattern_the_line_after_the_device_start(self):
        watcher = watch(None, [START, line(100, "I", "erhe", "x")])
        self.assertIsNone(watcher.outcome)
        watcher.feed(READY)
        self.assertEqual((watcher.outcome, watcher.matched), ("matched", READY))

    def test_without_a_pattern_a_refusal_fails(self):
        self.assertEqual(watch(None, [START, line(100, "I", "erhe", "x"), HEADER] + REASONS + [MAIN_END]).outcome, "refused")

    def test_the_line_after_the_device_start_is_logged(self):
        source = (tool.ROOT / "src" / "erhe" / "graphics" / "erhe_graphics" / "device.cpp").read_text(encoding="utf-8")
        self.assertRegex(source, tool.DEVICE_READY)

    def test_refusal(self):
        watcher = watch("refused", [START, HEADER, REASONS[0]])
        self.assertIsNone(watcher.outcome)
        watcher.feed(REASONS[1])
        self.assertEqual(watcher.outcome, "matched")
        self.assertEqual(watcher.refusal, [HEADER] + REASONS)
        self.assertEqual(watch("never", [START, HEADER] + REASONS + [MAIN_END]).outcome, "refused")

    def test_crash(self):
        crash = line(100, "F", "libc", "Fatal signal 6 (SIGABRT), code -1")
        self.assertEqual(watch("never", [START, crash, DIED]).outcome, "crashed")
        java = line(100, "E", "AndroidRuntime", "FATAL EXCEPTION: SDLThread")
        self.assertEqual(watch("never", [START, java, DIED]).outcome, "crashed")

    def test_end_of_main_and_of_the_process(self):
        self.assertEqual(watch("never", [START, MAIN_END]).outcome, "ended")
        self.assertEqual(watch("never", [START, DIED]).outcome, "ended")

    def test_time_out(self):
        watcher = watch("never", [START, line(100, "I", "erhe", "x")])
        watcher.time_out()
        self.assertEqual(watcher.outcome, "timed out")
        self.assertEqual(len(watcher.last_lines), 1)


if __name__ == "__main__":
    unittest.main()
