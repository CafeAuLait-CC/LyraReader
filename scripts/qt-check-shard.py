#!/usr/bin/env python3
"""Partition QtTest functions exactly once, retaining QTest lifecycle and data rows."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time
import signal
import xml.etree.ElementTree as ET

LIFECYCLE = {"initTestCase", "cleanupTestCase", "init", "cleanup"}
MAX_REPORT_BYTES = 64 * 1024 * 1024


def digest(value):
    return hashlib.sha256(value).hexdigest()


def file_digest(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(128 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def environment():
    env = os.environ.copy()
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", LYRA_READER_INDEX_CACHE="disabled")
    # These opt-ins are not CI coverage and include process-memory/real-device probes.
    for key in ("LYRA_READER_CHECK_PERFORMANCE", "LYRA_READER_CHECK_SCROLL_DRAG",
                "LYRA_READER_CHECK_VAULT", "LYRA_READER_CHECK_SETTINGS_ROOT",
                "LYRA_READER_MAC_ACCEPTANCE_INPUT", "LYRA_READER_MAC_ACCEPTANCE_OUTPUT"):
        env.pop(key, None)
    return env


def discover(binary, root):
    result = subprocess.run([str(binary), str(root), "-functions", "-nocrashhandler"],
                            env=environment(), capture_output=True, text=True, timeout=60)
    if result.returncode:
        raise ValueError(f"QtTest function discovery failed ({result.returncode}): {result.stderr[-4000:]}")
    functions = []
    for line in result.stdout.splitlines():
        match = re.fullmatch(r"([A-Za-z_][A-Za-z_0-9]*)\(\)", line.strip())
        if not match:
            if line.strip():
                raise ValueError(f"Unexpected QtTest function-list line: {line!r}")
            continue
        name = match[1]
        if name not in LIFECYCLE and not name.endswith("_data"):
            functions.append(name)
    if not functions or len(functions) != len(set(functions)):
        raise ValueError("QtTest reported an empty or duplicate function registry")
    return functions


def make_plan(functions, count):
    if count < 1 or count > 64 or len(functions) < count:
        raise ValueError("Shard count must be 1..64 with at least one function per shard")
    return {"schema_version": 1, "registry_sha256": digest("\n".join(functions).encode()),
            "functions": functions, "shards": [functions[i::count] for i in range(count)]}


def read_json(path):
    if path.stat().st_size > MAX_REPORT_BYTES:
        raise ValueError(f"Report exceeds its size bound: {path}")
    return json.loads(path.read_text())


def validate_plan(plan):
    functions, shards = plan["functions"], plan["shards"]
    if not functions or not shards or any(not s for s in shards):
        raise ValueError("Empty function registry or shard")
    if any(re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", f) is None or f in LIFECYCLE or f.endswith("_data") for f in functions):
        raise ValueError("Invalid function in shard plan")
    flat = [f for shard in shards for f in shard]
    if len(flat) != len(set(flat)) or set(flat) != set(functions) or len(functions) != len(set(functions)):
        raise ValueError("Shard plan duplicates or omits registered functions")
    if digest("\n".join(functions).encode()) != plan["registry_sha256"]:
        raise ValueError("The shard registry digest is inconsistent")


def xml_functions(path, expected):
    if not path.is_file() or path.stat().st_size > MAX_REPORT_BYTES:
        raise ValueError("QtTest XML is missing or exceeds its size bound")
    root = ET.parse(path).getroot()
    names = [f.attrib["name"] for f in root.findall("TestFunction")]
    if len(names) != len(set(names)):
        raise ValueError("Duplicate QtTest XML functions")
    if not {"initTestCase", "cleanupTestCase"}.issubset(names):
        raise ValueError("QtTest lifecycle did not complete")
    actual = [f for f in names if f not in LIFECYCLE]
    if actual != expected:
        raise ValueError("QtTest did not execute exactly the selected function list")
    if any(i.attrib.get("type") not in ("pass", "skip", "xfail") for i in root.iter("Incident")):
        raise ValueError("QtTest XML contains a failing incident")
    if not any(i.attrib.get("type") == "pass" for f in root.findall("TestFunction")
               if f.attrib["name"] not in LIFECYCLE for i in f.findall("Incident")):
        raise ValueError("Shard ran no passing test data rows")
    return {"functions": actual, "passed_rows": sum(i.attrib.get("type") == "pass" for f in root.findall("TestFunction")
            if f.attrib["name"] not in LIFECYCLE for i in f.findall("Incident")),
            "skipped_incidents": sum(i.attrib.get("type") == "skip" for i in root.iter("Incident"))}


def verify_coverage(plan, reports):
    validate_plan(plan)
    if len(reports) != len(plan["shards"]):
        raise ValueError("Missing or extra shard report")
    seen = set()
    for report in reports:
        index = report["shard"]
        if not isinstance(index, int) or index in seen or not 1 <= index <= len(plan["shards"]):
            raise ValueError("Duplicate or invalid shard identity")
        seen.add(index)
        if report.get("exit_code") != 0 or not report.get("complete"):
            raise ValueError(f"Shard {index} did not complete successfully")
        if any(report.get(k) != plan.get(k) for k in ("source_commit", "qt_version", "binary_sha256")):
            raise ValueError(f"Shard {index} has a different build identity")
        if report.get("registry_sha256") != plan["registry_sha256"] or report.get("functions") != plan["shards"][index - 1]:
            raise ValueError(f"Shard {index} registry or coverage differs from its plan")
    return sum(len(report["functions"]) for report in reports)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    plan = sub.add_parser("plan")
    plan.add_argument("--binary", type=Path, required=True)
    plan.add_argument("--root", type=Path, required=True)
    plan.add_argument("--shards", type=int, default=6)
    plan.add_argument("--output", type=Path, required=True)
    plan.add_argument("--qt-version", default="")
    run = sub.add_parser("run")
    run.add_argument("--binary", type=Path, required=True)
    run.add_argument("--root", type=Path, required=True)
    run.add_argument("--plan", type=Path, required=True)
    run.add_argument("--shard", type=int, required=True)
    run.add_argument("--output", type=Path, required=True)
    run.add_argument("--timeout", type=int, default=900)
    verify = sub.add_parser("verify")
    verify.add_argument("--plan", type=Path, required=True)
    verify.add_argument("--reports", type=Path, nargs="+", required=True)
    verify.add_argument("--qt-version", required=True)
    args = parser.parse_args()
    try:
        if args.command == "plan":
            value = make_plan(discover(args.binary.resolve(), args.root.resolve()), args.shards)
            value.update(source_commit=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=args.root, text=True).strip(),
                         qt_version=args.qt_version, binary_sha256=file_digest(args.binary))
            validate_plan(value)
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(json.dumps(value, indent=2) + "\n")
            print(f"Planned {len(value['functions'])} functions across {len(value['shards'])} nonempty shards")
            return
        value = read_json(args.plan)
        validate_plan(value)
        if args.command == "verify":
            if value.get("source_commit") != subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() or value.get("qt_version") != args.qt_version:
                raise ValueError("Coverage plan belongs to a different merge result or Qt SDK")
            count = verify_coverage(value, [read_json(p) for p in args.reports])
            print(f"Complete coverage: {count} functions, each exactly once; lifecycle/data rows run by QtTest")
            return
        if args.shard < 1 or args.shard > len(value["shards"]):
            raise ValueError("Shard index is outside the plan")
        if value.get("source_commit") != subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=args.root, text=True).strip() or value.get("binary_sha256") != file_digest(args.binary):
            raise ValueError("Shard plan belongs to a different merge result or binary")
        if discover(args.binary.resolve(), args.root.resolve()) != value["functions"]:
            raise ValueError("Downloaded binary does not match the planned function registry")
        selected = value["shards"][args.shard - 1]
        args.output.mkdir(parents=True, exist_ok=True)
        xml = args.output / "checks.xml"
        log = args.output / "checks.log"
        summary = {"schema_version": 1, "complete": False, "shard": args.shard,
                   "registry_sha256": value["registry_sha256"], "functions": selected,
                   "source_commit": value["source_commit"], "qt_version": value["qt_version"],
                   "binary_sha256": value["binary_sha256"]}
        print(f"Running shard {args.shard}/{len(value['shards'])}: {len(selected)} functions with all data rows", flush=True)
        start = time.monotonic()
        with log.open("w") as stream:
            with subprocess.Popen([str(args.binary.resolve()), str(args.root.resolve()), *selected,
                    "-nocrashhandler", "-o", "-,txt", "-o", str(xml.resolve()) + ",xml"],
                    env=environment(), stdout=stream, stderr=subprocess.STDOUT,
                    start_new_session=True) as process:
                try:
                    code = process.wait(timeout=args.timeout)
                except subprocess.TimeoutExpired:
                    # Only this runner's new process group, including its scratch helpers.
                    os.killpg(process.pid, signal.SIGTERM)
                    try:
                        process.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGKILL)
                        process.wait()
                    code = 124
        summary.update(exit_code=code, seconds=round(time.monotonic() - start, 3))
        try:
            if code:
                raise ValueError(f"QtTest shard exited {code}")
            summary.update(xml_functions(xml, selected), complete=True)
        except (ValueError, OSError, ET.ParseError) as error:
            summary["validation_error"] = str(error)
            raise
        finally:
            (args.output / "result.json").write_text(json.dumps(summary, indent=2) + "\n")
            # Stream bounded chunks; no need to hold the full Qt log in memory.
            with log.open() as stream:
                for line in stream:
                    print(line, end="")
        print(f"Shard {args.shard}: {summary['passed_rows']} passed data rows", flush=True)
    except (ValueError, KeyError, TypeError, OSError, ET.ParseError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Qt sharding failed: {error}\n")


if __name__ == "__main__":
    main()
