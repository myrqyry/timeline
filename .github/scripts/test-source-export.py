"""Verify the committed release source boundary, independent of the checkout."""
import io
from pathlib import Path
import subprocess
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
# These are development guidance, not build inputs or corresponding source.
EXCLUDED_NAMES = {"AGENTS.md", "ACTIVE_WORK.md"}
EXCLUDED_DIRS = {".agents", ".meristem"}
# Timeline's optional format-command aliases are symlinks; the underlying
# executable script is retained. Source archives permit only regular files.
FORMAT_LINKS = {"build-aux/run-clang-format", "build-aux/run-gersemi",
                "build-aux/run-swift-format"}

def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args])

class SourceExport(unittest.TestCase):
    def test_exact_public_source(self):
        expected = {}
        for entry in git("ls-tree", "-rz", "HEAD").split(b"\0"):
            if not entry:
                continue
            meta, name = entry.split(b"\t", 1)
            name = name.decode()
            mode, kind, oid = meta.decode().split()
            parts = name.split("/")
            if parts[0] in EXCLUDED_DIRS or parts[-1] in EXCLUDED_NAMES:
                continue
            if name in FORMAT_LINKS:
                self.assertEqual(mode, "120000")
                self.assertEqual(git("cat-file", "blob", oid), b".run-format.zsh")
                continue
            self.assertIn(mode, {"100644", "100755"}, name)
            self.assertEqual(kind, "blob")
            expected[name] = (mode, oid)
        # Archive text conversion must not depend on the runner configuration.
        raw = git("-c", "core.autocrlf=false", "-c", "core.eol=lf", "archive", "--format=tar", "--prefix=source/", "HEAD")
        with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
            files = {}
            for member in archive:
                self.assertTrue(member.name == "source" or member.name.startswith("source/"))
                self.assertTrue(member.isdir() or member.isfile(), member.name)
                if member.isfile():
                    name = member.name.removeprefix("source/")
                    self.assertNotIn(name, files)
                    files[name] = member
            self.assertEqual(set(files), set(expected))
            for name, member in files.items():
                mode, oid = expected[name]
                self.assertEqual(archive.extractfile(member).read(), git("cat-file", "blob", oid), name)
                self.assertEqual(bool(member.mode & 0o111), mode == "100755", name)
            self.assertIn("LICENSE", files)
            self.assertIn("CMakeLists.txt", files)

if __name__ == "__main__":
    unittest.main()
