# SPDX-License-Identifier: GPL-3.0-only
"""Test mode changes with a temporary home and simulated WirePlumber."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


class ModeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        session = Path(temp.name) / "session"
        self.enterContext(patch.dict(os.environ, HOME=temp.name, XDG_RUNTIME_DIR=str(session)))
        import importlib
        import camera_mode
        self.cam = m = importlib.reload(camera_mode)
        self.enterContext(patch.object(m, "check_platform"))
        self.enterContext(patch.object(m, "output", side_effect=AssertionError("Unexpected system command")))
        self.nodes = self.enterContext(patch.object(m, "nodes", return_value=[]))
        self.restart = self.enterContext(patch.object(m, "restart", side_effect=m.prepare))
        self.enterContext(patch.object(m.time, "sleep"))
        self.assertEqual(m.ROOT.parent.parent.parent, Path(temp.name))
        for filename in m.FILES:
            path = m.ROOT / filename
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        m.write(m.PREFS, json.dumps(m.DEFAULTS))

    def test_deferred_modes(self):
        m = self.cam
        m.apply("normal", next_login=True)
        self.assertFalse(m.ENV.exists())
        m.prepare()
        self.assertIn("SURFACE_FRONT_MIRROR=1", m.ENV.read_text())
        m.apply("eco", {"rear_flip": False}, next_login=True)
        m.prepare()
        env = m.ENV.read_text()
        self.assertIn("SURFACE_ECO=1", env)
        self.assertIn("SURFACE_MIRROR=1", env)
        self.assertNotIn("SURFACE_FRONT_MIRROR", env)
        self.assertNotIn("SURFACE_REAR_FLIP", env)
        m.apply("original", next_login=True)
        self.assertFalse(m.CONF.exists() or m.ENV.exists())
        self.restart.assert_not_called()

    def test_package_change_clears_environment(self):
        m = self.cam
        m.apply("normal", next_login=True)
        m.prepare()
        self.assertTrue(m.ENV.is_file())
        m.check_platform.side_effect = RuntimeError("Package changed")
        with self.assertRaisesRegex(RuntimeError, "Package changed"):
            m.prepare()
        self.assertFalse(m.ENV.exists())
        m.apply("original", next_login=True)

    def test_busy_stream(self):
        self.nodes.return_value = [("speaker", "Audio/Sink", "running")]
        with self.assertRaisesRegex(RuntimeError, "Stop audio"):
            self.cam.apply("normal")
        self.restart.assert_not_called()
        self.assertFalse(self.cam.CONF.exists())

    def test_missing_camera_rolls_back(self):
        m = self.cam
        m.apply("normal", next_login=True)
        m.prepare()
        saved = m.ENV.read_text()
        self.nodes.return_value = [("libcamera_input.example.CAMF", "Video/Source", "idle")]
        with self.assertRaisesRegex(RuntimeError, "Both cameras"):
            m.apply("eco")
        self.assertEqual(self.restart.call_count, 2)
        self.assertEqual(m.preferences(), m.DEFAULTS)
        self.assertEqual(m.ENV.read_text(), saved)

    def test_foreign_override(self):
        m = self.cam
        m.write(m.CONF, "[Service]\n# local changes\n")
        with self.assertRaisesRegex(RuntimeError, "unrelated"):
            m.apply("original", next_login=True)
        self.assertIn("local changes", m.CONF.read_text())


if __name__ == "__main__":
    unittest.main()
