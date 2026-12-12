"""Coverage, data-row and failure propagation contracts for the Qt shard driver."""
import copy
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET
from unittest.mock import patch

SCRIPT = Path(__file__).with_name("qt-check-shard.py")
spec = importlib.util.spec_from_file_location("qt_check_shard", SCRIPT)
shard = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shard)


class ShardChecks(unittest.TestCase):
    def test_each_registered_function_occurs_once_in_a_nonempty_shard(self):
        names = [f"check{i}" for i in range(101)]
        plan = shard.make_plan(names, 6)
        shard.validate_plan(plan)
        self.assertEqual(sorted(f for group in plan["shards"] for f in group), sorted(names))
        reports = [dict(complete=True, exit_code=0, shard=i + 1, registry_sha256=plan["registry_sha256"], functions=group)
                   for i, group in enumerate(plan["shards"])]
        self.assertEqual(shard.verify_coverage(plan, reports), 101)
        for mutation in (reports[:-1], reports + [reports[0]], [reports[0]] * 6):
            with self.assertRaises(ValueError):
                shard.verify_coverage(plan, mutation)
        for field, value in [("complete", False), ("exit_code", 1), ("registry_sha256", "different"),
                             ("functions", ["other"]), ("qt_version", "other")]:
            changed = copy.deepcopy(reports)
            changed[0][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                shard.verify_coverage(plan, changed)

    def test_malformed_registry_and_empty_shards_fail_closed(self):
        for count in (0, -1, 65, 3):
            with self.assertRaises(ValueError):
                shard.make_plan(["first", "second"], count)
        for names in (["first", "first"], ["initTestCase", "other"], ["first_data", "other"], ["first:row", "other"]):
            with self.assertRaises(ValueError):
                shard.validate_plan(shard.make_plan(names, 1))

    def test_discovery_omits_lifecycle_and_data_providers_but_never_silently_deduplicates(self):
        good = subprocess.CompletedProcess([], 0, "initTestCase()\nfirst()\nfirst_data()\nsecond()\ncleanupTestCase()\n", "")
        with patch.object(shard.subprocess, "run", return_value=good):
            self.assertEqual(shard.discover(Path("binary"), Path("root")), ["first", "second"])
        for text in ("first()\nfirst()\n", "", "unexpected output\n", "first:row()\n"):
            with patch.object(shard.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, text, "")), self.assertRaises(ValueError):
                shard.discover(Path("binary"), Path("root"))

    def test_cli_preserves_rows_and_rejects_noop_failure_timeout_and_changed_binary(self):
        with tempfile.TemporaryDirectory(prefix="qt-shard-test-") as directory:
            root = Path(__file__).resolve().parents[1]
            work = Path(directory)
            binary = work / "fixture"
            binary.write_text(textwrap.dedent('''\
                #!/usr/bin/env python3
                import os, sys, time
                import xml.etree.ElementTree as E
                if '-functions' in sys.argv:
                    print('first()\\nsecond()');sys.exit(0)
                if os.environ.get('SHARD_TEST_SLEEP'):time.sleep(30)
                if os.environ.get('SHARD_TEST_NOOP'):sys.exit(0)
                selected=sys.argv[2:sys.argv.index('-nocrashhandler')]
                output=next(sys.argv[i+1][:-4] for i in range(len(sys.argv)-1) if sys.argv[i]=='-o' and sys.argv[i+1].endswith(',xml'))
                case=E.Element('TestCase',name='ShardFixture')
                for name in ['initTestCase',*selected,'cleanupTestCase']:
                    f=E.SubElement(case,'TestFunction',name=name)
                    for row in range(3 if name=='first' else 1):
                        incident=E.SubElement(f,'Incident',type='fail' if os.environ.get('SHARD_TEST_FAIL') and name=='first' else 'pass')
                        if name=='first':E.SubElement(incident,'DataTag').text=str(row)
                E.ElementTree(case).write(output)
                sys.exit(1 if os.environ.get('SHARD_TEST_FAIL') else 0)
            '''))
            binary.chmod(0o755)
            plan = work / "plan.json"
            env = os.environ.copy()
            for key in ("SHARD_TEST_SLEEP", "SHARD_TEST_NOOP", "SHARD_TEST_FAIL"):
                env.pop(key, None)
            result = subprocess.run([sys.executable, str(SCRIPT), "plan", "--binary", str(binary), "--root", str(root),
                                     "--shards", "1", "--qt-version", "fixture", "--output", str(plan)], env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            def run(name, extra=None, timeout="10"):
                command = [sys.executable, str(SCRIPT), "run", "--binary", str(binary), "--root", str(root),
                           "--plan", str(plan), "--shard", "1", "--output", str(work/name), "--timeout", timeout]
                return subprocess.run(command, env=env | (extra or {}), capture_output=True, text=True, timeout=20)
            good = run("good")
            self.assertEqual(good.returncode, 0, good.stderr)
            report = json.loads((work/"good/result.json").read_text())
            self.assertEqual(report["passed_rows"], 4)
            self.assertEqual([f.attrib['name'] for f in ET.parse(work/"good/checks.xml").getroot().findall('TestFunction')],
                             ['initTestCase', 'first', 'second', 'cleanupTestCase'])
            for flag in ("SHARD_TEST_NOOP", "SHARD_TEST_FAIL", "SHARD_TEST_SLEEP"):
                result = run(flag, {flag: "1"}, timeout="1")
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(json.loads((work/flag/"result.json").read_text())["complete"])
            binary.write_text(binary.read_text()+"\n# Changed after planning\n")
            changed = run("changed")
            self.assertNotEqual(changed.returncode, 0)
            self.assertIn("different merge result or binary", changed.stderr)


if __name__ == "__main__":
    unittest.main()
