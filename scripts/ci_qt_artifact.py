#!/usr/bin/env python3
"""Transfer only runnable Qt checks, fixtures and a disposable installation between CI jobs."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tarfile
import tempfile

BUILD = "build/desktop-qt-debug/"
INSTALL = "build/ci-qt/install/"
MANIFEST = "build/ci-qt/bundle-manifest.json"
FIXED = {
    BUILD + "LyraReader", BUILD + "LyraReaderChecks", BUILD + "LyraReaderIconChecks",
    BUILD + "CTestTestfile.cmake", "build/ci-qt/function-plan.json",
    "vendor/pdfium-linux/lib/libpdfium.so", "vendor/pdfium-linux/VERSION",
}
MAX_FILES = 4096
MAX_BYTES = 2 * 1024 * 1024 * 1024


def allowed(name):
    path = PurePosixPath(name)
    return (not path.is_absolute() and ".." not in path.parts and str(path) == name
            and (name in FIXED or name.startswith(INSTALL) or name.startswith(BUILD + "fixtures/")))


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(128 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def commit(root):
    return subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()


def pack(root, destination, qt):
    paths = set(FIXED)
    for directory in (INSTALL, BUILD + "fixtures/"):
        parent = root / directory
        if not parent.is_dir() or parent.is_symlink():
            raise ValueError(f"Required artifact directory is missing: {directory}")
        paths.update(str(p.relative_to(root)) for p in parent.rglob("*") if p.is_file())
    if len(paths) > MAX_FILES:
        raise ValueError("Too many bundle files")
    files = []
    total = 0
    for name in sorted(paths):
        path = root / name
        if not allowed(name) or not path.is_file() or path.is_symlink():
            raise ValueError(f"Missing or unsafe bundle file: {name}")
        total += path.stat().st_size
        if total > MAX_BYTES:
            raise ValueError("Qt bundle exceeds 2 GiB")
        files.append({"path": name, "bytes": path.stat().st_size, "mode": path.stat().st_mode & 0o777,
                      "sha256": digest(path)})
    plan = json.loads((root / "build/ci-qt/function-plan.json").read_text())
    if plan.get("source_commit") != commit(root) or plan.get("qt_version") != qt or plan.get("binary_sha256") != digest(root / (BUILD + "LyraReaderChecks")):
        raise ValueError("Function plan does not match the packaged source/binary/Qt SDK")
    manifest = root / MANIFEST
    manifest.parent.mkdir(parents=True, exist_ok=True)
    manifest.write_text(json.dumps({"schema_version": 1, "source_commit": commit(root),
                                   "qt_version": qt, "files": files}, indent=2) + "\n")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(destination, "w:gz") as archive:
        for name in [MANIFEST, *sorted(paths)]:
            archive.add(root / name, arcname=name, recursive=False)
    print(f"Packaged {len(files)} runtime files, {total} uncompressed bytes; no object/archive/target directories")


def unpack(root, source, qt):
    # Verify the complete archive in scratch before publishing even one executable.
    with tempfile.TemporaryDirectory(prefix="lyra-qt-bundle-") as directory:
        stage = Path(directory)
        seen = set()
        total = 0
        payload_total = 0
        with tarfile.open(source, "r:gz") as archive:
            for member in archive:
                name = member.name
                if not member.isfile() or name in seen or (name != MANIFEST and not allowed(name)):
                    raise ValueError(f"Unsafe or duplicate bundle member: {name}")
                seen.add(name)
                total += member.size
                if len(seen) > MAX_FILES + 1 or member.size < 0 or total > MAX_BYTES + 1024 * 1024:
                    raise ValueError("Bundle exceeds its file/size bounds")
                if name == MANIFEST:
                    if member.size > 1024 * 1024:
                        raise ValueError("Manifest exceeds 1 MiB")
                else:
                    payload_total += member.size
                    if payload_total > MAX_BYTES:
                        raise ValueError("Runtime payload exceeds its size bound")
                target = stage / name
                target.parent.mkdir(parents=True, exist_ok=True)
                stream = archive.extractfile(member)
                if stream is None:
                    raise ValueError("Bundle member has no contents")
                with stream, target.open("wb") as output:
                    shutil.copyfileobj(stream, output, 128 * 1024)
                target.chmod(member.mode & 0o777)
        manifest = json.loads((stage / MANIFEST).read_text())
        if manifest["source_commit"] != commit(root) or manifest["qt_version"] != qt:
            raise ValueError("Artifact source commit or Qt SDK does not match this job")
        files = manifest["files"]
        names = [f["path"] for f in files]
        if len(names) != len(set(names)) or set(names) | {MANIFEST} != seen or not FIXED.issubset(names):
            raise ValueError("Bundle manifest coverage is incomplete or duplicated")
        for row in files:
            path = stage / row["path"]
            if (not allowed(row["path"]) or path.stat().st_size != row["bytes"]
                    or digest(path) != row["sha256"] or (path.stat().st_mode & 0o777) != row["mode"]):
                raise ValueError(f"Artifact integrity failure: {row['path']}")
        for name in sorted(seen):
            target = root / name
            if not target.resolve().is_relative_to(root.resolve()):
                raise ValueError("Artifact destination escapes the checkout")
            for parent in target.parents:
                if parent == root:
                    break
                if parent.is_symlink():
                    raise ValueError("Artifact destination traverses a symbolic link")
            if target.is_symlink():
                raise ValueError("Artifact destination is a symbolic link")
        for name in sorted(seen):
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            # copy2 preserves executable modes across runner boundaries and filesystems.
            shutil.copy2(stage / name, target)
    print(f"Verified and restored {len(files)} runtime files for Qt {qt}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("pack", "unpack"))
    parser.add_argument("--root", type=Path, default=Path.cwd())
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--qt-version", required=True)
    args = parser.parse_args()
    try:
        (pack if args.command == "pack" else unpack)(args.root.resolve(), args.archive.resolve(), args.qt_version)
    except (ValueError, KeyError, OSError, tarfile.TarError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Qt artifact transfer failed: {error}\n")


if __name__ == "__main__":
    main()
