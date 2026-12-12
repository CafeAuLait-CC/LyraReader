#!/usr/bin/env python3
"""Select PR gates conservatively; keep required compatibility checks explicit."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess

QT_CRATES = ("crates/lyra-reader-desktop-ffi/", "crates/lyra-reader-runtime/")
SHARED_MAC_ASSETS = (
    "apps/macos/Resources/Fonts/", "apps/macos/Support/AppIcon.icns",
    "apps/macos/Support/LyraAIIcon.svg", "apps/macos/Support/LyraReader-Interleaf.svg",
)


def select(paths, event):
    # Push/dispatch/unknown events are full gates, including docs-only master pushes.
    if event != "pull_request" or not paths:
        return dict(rust=True, macos=True, linux=True)
    result = dict(rust=False, macos=False, linux=False)
    for path in paths:
        if path in ("README.md", "LICENSE", "THIRD-PARTY-NOTICES.md") or path.startswith("docs/"):
            continue
        if path.startswith((".github/", "scripts/", ".cargo/", "tests/")) or path in (
            "Cargo.toml", "Cargo.lock", "rust-toolchain", "rust-toolchain.toml",
        ) or path.startswith(SHARED_MAC_ASSETS):
            return dict(rust=True, macos=True, linux=True)
        if path.startswith(QT_CRATES):
            result.update(rust=True, linux=True)
        elif path.startswith("apps/desktop-qt/"):
            result["linux"] = True
        elif path.startswith(("apps/macos/", ".swiftpm/")) or path in ("Package.swift", "Package.resolved"):
            result["macos"] = True
        else:
            # New roots and dependencies must not acquire a silent skip policy.
            return dict(rust=True, macos=True, linux=True)
    return result


def require_gate(needs, platform, jobs):
    changes = needs.get("changes", {})
    if changes.get("result") != "success":
        raise ValueError("Path selection failed; no compatibility gate can pass")
    value = changes.get("outputs", {}).get(platform)
    if value not in ("true", "false"):
        raise ValueError("Missing or invalid path-selection output")
    expected = "success" if value == "true" else "skipped"
    failures = [f"{job}={needs.get(job, {}).get('result', 'missing')}" for job in jobs
                if needs.get(job, {}).get("result") != expected]
    if failures:
        raise ValueError(f"Expected {expected}: " + ", ".join(failures))
    return value == "true"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    paths = commands.add_parser("paths")
    paths.add_argument("--event", default=os.environ.get("GITHUB_EVENT_NAME", ""))
    paths.add_argument("--event-file", type=Path, default=os.environ.get("GITHUB_EVENT_PATH"))
    gate = commands.add_parser("gate")
    gate.add_argument("platform", choices=("macos", "linux"))
    gate.add_argument("jobs", nargs="+")
    args = parser.parse_args()
    try:
        if args.command == "gate":
            needed = require_gate(json.loads(os.environ["NEEDS_JSON"]), args.platform, args.jobs)
            print("All required gates succeeded" if needed else "PR paths intentionally require no work on this platform")
            return
        changed = []
        if args.event == "pull_request":
            if args.event_file is None:
                raise ValueError("A PR event file is required")
            event = json.loads(args.event_file.read_text())
            base = event["pull_request"]["base"]["sha"]
            if not isinstance(base, str) or re.fullmatch(r"[a-fA-F0-9]{40,64}", base) is None:
                raise ValueError("Invalid PR base commit")
            # HEAD is actions/checkout's merge result. Never check out the PR head instead.
            data = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD", "--"])
            changed = [os.fsdecode(p) for p in data.split(b"\0") if p]
        selected = select(changed, args.event)
        print(json.dumps({"event": args.event, "changed_paths": changed, "gates": selected}, sort_keys=True))
        if output := os.environ.get("GITHUB_OUTPUT"):
            with open(output, "a", encoding="utf-8") as stream:
                for key, value in selected.items():
                    stream.write(f"{key}={str(value).lower()}\n")
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"CI selection failed: {error}\n")


if __name__ == "__main__":
    main()
