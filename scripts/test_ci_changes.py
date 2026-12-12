"""Fail-closed path and required-context contracts for the CI graph."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import re
import unittest

from ci_changes import require_gate, select


class ChangesChecks(unittest.TestCase):
    def test_document_only_pr_has_no_builds_but_push_always_runs_everything(self):
        paths = ["README.md", "LICENSE", "docs/example.md"]
        self.assertEqual(select(paths, "pull_request"), dict(rust=False, macos=False, linux=False))
        for event in ("push", "workflow_dispatch", "merge_group", ""):
            self.assertTrue(all(select(paths, event).values()))
        self.assertTrue(all(select([], "pull_request").values()))

    def test_platform_paths_and_mixed_changes_keep_their_real_consumers(self):
        for path in ("apps/macos/Package.swift", "apps/macos/Sources/LyraReaderKit/ReaderMath.swift"):
            self.assertEqual(select([path], "pull_request"), dict(rust=False, macos=True, linux=False))
        self.assertEqual(select(["apps/desktop-qt/qml/Main.qml"], "pull_request"), dict(rust=False, macos=False, linux=True))
        for crate in ("lyra-reader-desktop-ffi", "lyra-reader-runtime"):
            self.assertEqual(select([f"crates/{crate}/src/lib.rs"], "pull_request"), dict(rust=True, macos=False, linux=True))
        self.assertEqual(select(["apps/macos/Package.swift", "apps/desktop-qt/CMakeLists.txt"], "pull_request"), dict(rust=False, macos=True, linux=True))

    def test_shared_unknown_and_ci_paths_never_skip_a_platform(self):
        for path in ("Cargo.lock", "Cargo.toml", "rust-toolchain.toml", ".cargo/config.toml",
                     "crates/lyra-reader-ai/src/lib.rs", "tests/fixtures/new.json",
                     ".github/workflows/ci.yml", "scripts/build-qt.sh", "new-root/source.c"):
            with self.subTest(path=path):
                self.assertTrue(all(select([path], "pull_request").values()))
        # A deletion/rename's old name matters too: git diff deliberately omits rename detection.
        self.assertTrue(all(select(["crates/removed/src/lib.rs", "docs/moved.md"], "pull_request").values()))

    def test_cli_counts_both_sides_of_a_shared_file_renamed_into_docs(self):
        script = Path(__file__).with_name("ci_changes.py").resolve()
        with tempfile.TemporaryDirectory(prefix="ci-path-rename-") as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "--quiet", "--initial-branch=fixture", str(root)], check=True)
            history = (
                "commit refs/heads/fixture\nmark :1\n"
                "committer CI Fixture <ci@example.invalid> 1 +0000\n"
                "data 4\nbase\n"
                "M 100644 inline crates/shared/src/lib.rs\ndata 7\nshared\n\n"
                "commit refs/heads/fixture\nmark :2\n"
                "committer CI Fixture <ci@example.invalid> 2 +0000\n"
                "data 4\nmove\nfrom :1\n"
                "R crates/shared/src/lib.rs docs/moved.md\n\ndone\n"
            )
            # Local synthetic object history avoids invoking commit signing or hooks.
            subprocess.run(["git", "fast-import", "--quiet"], input=history, text=True, cwd=root, check=True)
            base = subprocess.check_output(["git", "rev-parse", "HEAD^"], cwd=root, text=True).strip()
            event = root / "event.json"
            event.write_text(json.dumps({"pull_request": {"base": {"sha": base}}}))
            output = root / "output.txt"
            result = subprocess.run([sys.executable, str(script), "paths", "--event", "pull_request",
                                     "--event-file", str(event)], cwd=root,
                                    env=os.environ | {"GITHUB_OUTPUT": str(output)}, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            selection = json.loads(result.stdout)
            self.assertEqual(set(selection["changed_paths"]), {"crates/shared/src/lib.rs", "docs/moved.md"})
            self.assertTrue(all(selection["gates"].values()))
            self.assertEqual(set(output.read_text().splitlines()), {"rust=true", "macos=true", "linux=true"})

    def test_every_mac_asset_consumed_by_qt_is_classified_as_shared(self):
        root = Path(__file__).resolve().parents[1]
        cmake = (root / "apps/desktop-qt/CMakeLists.txt").read_text()
        paths = set(re.findall(r"apps/macos/[A-Za-z0-9_./-]+", cmake))
        self.assertGreaterEqual(len(paths), 4)
        for path in paths:
            with self.subTest(path=path):
                self.assertTrue(all(select([path], "pull_request").values()))

    def test_required_shim_accepts_skips_only_when_selection_intentionally_skips(self):
        for expected in (True, False):
            status = "success" if expected else "skipped"
            needs = {"changes": {"result": "success", "outputs": {"macos": str(expected).lower()}},
                     "build": {"result": status}, "tests": {"result": status}}
            self.assertEqual(require_gate(needs, "macos", ["build", "tests"]), expected)
            for failure in ("failure", "cancelled", "missing", "skipped" if expected else "success"):
                needs["tests"]["result"] = failure
                with self.subTest(expected=expected, failure=failure), self.assertRaises(ValueError):
                    require_gate(needs, "macos", ["build", "tests"])

    def test_selection_failure_or_missing_flags_cannot_produce_green_checks(self):
        for changes in ({}, {"result": "failure", "outputs": {"linux": "false"}},
                        {"result": "success", "outputs": {}}, {"result": "success", "outputs": {"linux": "unknown"}}):
            with self.assertRaises(ValueError):
                require_gate({"changes": changes, "tests": {"result": "success"}}, "linux", ["tests"])


if __name__ == "__main__":
    unittest.main()
