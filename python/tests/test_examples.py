# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 Joe Zou
"""Smoke tests for the shipped examples — no camera required.

The capture examples need hardware, so only their syntax and command-line
parsing are checked here.

Run with::

    cd python
    python -m pytest tests/   # or:  python tests/test_examples.py
"""
from __future__ import annotations

import os
import subprocess
import sys
import unittest

PYTHON_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXAMPLES = os.path.join(PYTHON_DIR, "examples")
sys.path.insert(0, PYTHON_DIR)

import u3v_cam  # noqa: E402


def _plugins_available() -> bool:
    try:
        u3v_cam.Processor().close()
        return True
    except Exception:
        return False


HAVE_PLUGINS = _plugins_available()


def run_example(name: str, *args: str) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env["PYTHONPATH"] = PYTHON_DIR + os.pathsep + env.get("PYTHONPATH", "")
    return subprocess.run([sys.executable, os.path.join(EXAMPLES, name), *args],
                          capture_output=True, text=True, env=env)


class ExampleSyntaxTests(unittest.TestCase):
    def test_all_examples_compile(self) -> None:
        for name in sorted(f for f in os.listdir(EXAMPLES) if f.endswith(".py")):
            with self.subTest(example=name):
                result = subprocess.run(
                    [sys.executable, "-m", "py_compile",
                     os.path.join(EXAMPLES, name)],
                    capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)


class ExampleCliTests(unittest.TestCase):
    """``--help`` exercises the imports and the argument parser without
    touching a camera, which ``py_compile`` cannot do."""

    CLI_EXAMPLES = ("burst_capture_raw.py",
                    "frameloss_freerun.py", "frameloss_trigger.py")

    def test_help_runs(self) -> None:
        for name in self.CLI_EXAMPLES:
            with self.subTest(example=name):
                result = run_example(name, "--help")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("usage", result.stdout.lower())


class BurstTriggerAccountingTests(unittest.TestCase):
    """Under an external trigger every frame the burst example discards costs
    one trigger pulse. A non-zero warm-up default therefore makes the example
    report fewer frames than the pulses that were sent, which reads as frame
    loss and is not. The default has to stay 0."""

    def test_warmup_defaults_to_zero(self) -> None:
        help_text = run_example("burst_capture_raw.py", "--help").stdout
        self.assertRegex(help_text, r"--warmup[^\n]*\n?[^\n]*default: 0")

    def test_gives_up_on_consecutive_timeouts(self) -> None:
        """Waiting for --count timeouts before giving up is hours on a long
        burst, so the stop condition counts timeouts since the last frame."""
        help_text = run_example("burst_capture_raw.py", "--help").stdout
        self.assertIn("--max-timeouts", help_text)
        self.assertIn("in a row", help_text)


class SampleProfileTests(unittest.TestCase):
    PATH = os.path.join(EXAMPLES, "camera_profile.json")

    def test_is_valid_json_with_both_sections(self) -> None:
        profile = u3v_cam.load_profile(self.PATH)
        self.assertIn("camera", profile)
        self.assertIn("isp", profile)

    @unittest.skipUnless(HAVE_PLUGINS, "processing plugins not installed")
    def test_every_isp_key_is_recognised(self) -> None:
        """A shipped sample that silently skips half its settings would teach
        users the wrong parameter names."""
        profile = u3v_cam.load_profile(self.PATH)
        with u3v_cam.Processor() as isp:
            self.assertEqual(isp.apply_isp_profile(profile["isp"]), [])
            self.assertAlmostEqual(isp.get_color_param("gamma.value"), 1.8, places=5)
            self.assertAlmostEqual(isp.get_color_param("rgb.red_gain"), 1.6, places=5)


if __name__ == "__main__":
    unittest.main()
