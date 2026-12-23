"""Check the Linux CI download path without running sudo or touching host APT."""

from contextlib import redirect_stdout
import hashlib
import io
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import ci_qt_apt as ci


class QtAptChecks(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.output = self.root / "out"
        self.enterContext(patch.dict(os.environ, GITHUB_OUTPUT=str(self.output)))
        self.run_apt = self.enterContext(patch.object(ci.subprocess, "run", side_effect=self.run_command))
        self.enterContext(redirect_stdout(io.StringIO()))
        self.calls = []
        self.name = "fonts_1%3a2+test_all.deb"
        self.payload = b"font"
        self.failures = set()
        self.downloads = []

    def run_command(self, command, **kwargs):
        self.assertTrue(kwargs["check"])
        source = (self.root / "ubuntu.list").read_text()
        self.assertIn("signed-by=/usr/share/keyrings/ubuntu-archive-keyring.gpg", source)
        mirror = next(i for i, url in enumerate(ci.MIRRORS) if url in source)
        step = next(arg for arg in ("update", "--print-uris", "--download-only", "--no-download")
                    if arg in command)
        self.calls.append((mirror, step))
        if step in ("update", "--download-only"):
            self.assertIn("timeout", command)
        else:
            self.assertNotIn("timeout", command)
        if (mirror, step) in self.failures:
            raise subprocess.CalledProcessError(124, command)
        if step == "--print-uris":
            digest = hashlib.sha256(self.payload).hexdigest()
            line = f"'https://example.invalid/font.deb' {self.name} 4 SHA256:{digest}"
            return subprocess.CompletedProcess(command, 0, stdout="Reading package lists...\n" + line)
        if step in ("--download-only", "--no-download"):
            folder = Path(next(x.split("=", 1)[1] for x in command if x.startswith("Dir::Cache::archives=")))
            archive = folder / self.name
            if step == "--download-only" and not archive.exists():
                self.downloads.append(self.name)
                archive.write_bytes(self.payload)
            self.assertEqual(archive.read_bytes(), self.payload)
        return subprocess.CompletedProcess(command, 0)

    def test_sdk_installer_cannot_bypass_the_shared_download_policy(self):
        root = Path(__file__).resolve().parents[1]
        action = (root / ".github/actions/setup-linux-qt/action.yml").read_text()
        sdk = action.split("uses: jurplel/install-qt-action@", 1)[1].split("\n    - ", 1)[0]
        self.assertIn("install-deps: 'false'", sdk)
        self.assertIn("fonts-noto-cjk", ci.RUNTIME)
        self.assertIn("libxcb-cursor0", ci.RUNTIME)

    def test_focused_rendering_uses_the_same_archives_without_a_second_apt_source(self):
        root = Path(__file__).resolve().parents[1]
        workflow = (root / ".github/workflows/ci.yml").read_text()
        focused = workflow.split("  linux-qt-focused:", 1)[1].split("  linux-qt-tests:", 1)[0]
        self.assertNotIn("sudo apt-get", focused)
        self.assertIn("profile: render", focused)
        ci.prepare(self.root)
        ci.install(self.root, "render")
        command = self.run_apt.call_args.args[0]
        self.assertIn("mesa-vulkan-drivers", command)
        self.assertIn("xvfb", command)
        self.assertNotIn("ninja-build", command)

    def test_cold_builder_seeds_runtime_and_bad_cache_is_refetched(self):
        ci.prepare(self.root)
        ci.install(self.root, "build")
        self.assertIn("ninja-build", self.run_apt.call_args.args[0])
        self.assertIn("mesa-vulkan-drivers", self.run_apt.call_args.args[0])
        self.assertEqual(self.downloads, [self.name])
        ci.install(self.root, "runtime")
        self.assertNotIn("ninja-build", self.run_apt.call_args.args[0])
        self.assertNotIn("mesa-vulkan-drivers", self.run_apt.call_args.args[0])
        self.assertEqual(self.downloads, [self.name])
        (self.root / "packages" / self.name).write_bytes(b"junk")
        ci.install(self.root, "runtime")
        self.assertEqual(len(self.downloads), 2)

    def test_changed_digest_changes_key_even_with_same_filename(self):
        ci.prepare(self.root)
        self.payload = b"next"
        ci.prepare(self.root)
        self.assertEqual(len(set(self.output.read_text().splitlines())), 2)

    def test_failed_index_selects_the_other_mirror(self):
        self.failures.add((0, "update"))
        ci.prepare(self.root)
        ci.install(self.root, "runtime")
        self.assertEqual(self.calls[:2], [(0, "update"), (1, "update")])
        self.assertEqual(self.calls[-1], (1, "--no-download"))

    def test_slow_download_refreshes_index_before_retry(self):
        self.failures.add((0, "--download-only"))
        ci.prepare(self.root)
        ci.install(self.root, "runtime")
        self.assertEqual(self.calls[-4:], [(1, "update"), (1, "--print-uris"),
                                          (1, "--download-only"), (1, "--no-download")])

    def test_both_downloads_failed_never_runs_installer(self):
        self.failures.update({(0, "--download-only"), (1, "--download-only")})
        ci.prepare(self.root)
        with self.assertRaises(subprocess.CalledProcessError):
            ci.install(self.root, "build")
        self.assertNotIn("--no-download", [step for _, step in self.calls])
        self.assertFalse((self.root / "packages").exists())

    def test_install_failure_propagates_without_retrying_dpkg(self):
        self.failures.add((0, "--no-download"))
        ci.prepare(self.root)
        with self.assertRaises(subprocess.CalledProcessError):
            ci.install(self.root, "runtime")
        self.assertEqual(self.calls[-1], (0, "--no-download"))
        self.assertTrue(all(mirror == 0 for mirror, _ in self.calls))
