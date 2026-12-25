#!/usr/bin/env python3
"""Exercise the SDK gate across separate, declared header roots."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CHECKER = ROOT / "tools/check_api_surface.py"


class ApiSurfaceTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.sdk = root / "libobs"
        self.websocket = root / "websocket"
        self.src = root / "src"
        for directory in (self.sdk, self.websocket, self.src):
            directory.mkdir()
        (self.sdk / "obs.h").write_text("EXPORT void obs_source_release(void *source);\n")
        (self.websocket / "obs-websocket-api.h").write_text(
            "static inline void obs_websocket_request_response_free(void *p) {}\n"
        )
        (self.src / "module.cpp").write_text(
            "void run() { obs_source_release(nullptr); obs_websocket_request_response_free(nullptr); }\n"
        )

    def check(self, *args):
        return subprocess.run(
            [sys.executable, str(CHECKER), "--sdk-dir", str(self.sdk),
             "--src", str(self.src), *map(str, args)],
            capture_output=True, text=True,
        )

    def test_separate_header_requires_explicit_root(self):
        red = self.check()
        self.assertEqual(red.returncode, 1)
        self.assertIn("obs_websocket_request_response_free", red.stdout)
        green = self.check("--header-dir", self.websocket)
        self.assertEqual(green.returncode, 0, green.stdout + green.stderr)

    def test_typo_is_never_whitelisted(self):
        (self.src / "bad.cpp").write_text("void bad() { obs_websocket_missing_typo(); }\n")
        result = self.check("--header-dir", self.websocket)
        self.assertEqual(result.returncode, 1)
        self.assertIn("obs_websocket_missing_typo", result.stdout)

    def test_missing_or_empty_header_root_fails(self):
        for extra in (self.websocket / "nonexistent", self.src):
            result = self.check("--header-dir", extra)
            self.assertEqual(result.returncode, 1)
            self.assertIn("header", result.stderr.lower())

    def test_empty_core_sdk_fails_even_with_external_header(self):
        (self.sdk / "obs.h").unlink()
        result = self.check("--header-dir", self.websocket)
        self.assertEqual(result.returncode, 1)
        self.assertIn("no declared", result.stderr.lower())


if __name__ == "__main__":
    unittest.main()
