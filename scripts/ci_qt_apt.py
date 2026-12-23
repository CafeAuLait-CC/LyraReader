"""Prepare verified Ubuntu packages for the Linux Qt jobs on GitHub-hosted runners."""

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

# Include the Linux dependencies normally requested by install-qt-action. Its
# separate, unbounded apt invocation is disabled in the composite action.
RUNTIME = """
python3 cmake libicu74 libqt6keychain1 libgl1 libxcb-cursor0
fonts-dejavu-core fonts-noto-core fonts-noto-cjk
build-essential libgl1-mesa-dev libgstreamer-gl1.0-0 libpulse-dev
libxcb-glx0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0
libxcb-render-util0 libxcb-render0 libxcb-shape0 libxcb-shm0 libxcb-sync1
libxcb-util1 libxcb-xfixes0 libxcb-xinerama0 libxcb1 libxkbcommon-dev
libxkbcommon-x11-0 libxcb-xkb-dev
""".split()
RENDER = "xvfb xauth libgl1-mesa-dri libglx-mesa0 mesa-vulkan-drivers libvulkan1".split()
BUILD = "ninja-build g++ pkg-config libicu-dev qtkeychain-qt6-dev ccache".split()
MIRRORS = ("http://azure.archive.ubuntu.com/ubuntu", "https://archive.ubuntu.com/ubuntu")


def apt(root, mirror, *args, limit=None, capture=False):
    # Scope sources to this command; never remove a runner's unrelated repositories.
    source = root / "ubuntu.list"
    source.write_text("".join(
        f"deb [signed-by=/usr/share/keyrings/ubuntu-archive-keyring.gpg] {mirror} {suite} main universe\n"
        for suite in ("noble", "noble-updates", "noble-security")
    ))
    command = [] if capture else ["sudo"]
    if limit:
        # A slow trickle evades APT's socket timeout. Never interrupt dpkg.
        command += ["timeout", "--kill-after=10s", f"{limit}s"]
    command += [
        "apt-get", "-o", f"Dir::Etc::sourcelist={source}", "-o", "Dir::Etc::sourceparts=-",
        "-o", "Acquire::Retries=2", "-o", "Acquire::http::Timeout=15",
        "-o", "Acquire::https::Timeout=15", "-o", "Acquire::Languages=none",
        "-o", "APT::Update::Error-Mode=any", "-o", "APT::Get::List-Cleanup=false",
        "--no-install-recommends", "--no-remove", "-y",
    ]
    return subprocess.run(command + list(args), check=True, text=True,
                          stdout=subprocess.PIPE if capture else None).stdout


def plan(root, mirror, packages):
    # Always resolve versions from signed indexes, even on a cache hit. Ask
    # APT for its exact archive names (including escaped epochs) and hashes.
    with tempfile.TemporaryDirectory(dir=root) as empty:
        lines = apt(root, mirror, "-o", f"Dir::Cache::archives={empty}",
                    "-o", "Acquire::ForceHash=SHA256", "--print-uris",
                    "--download-only", "install", *packages, capture=True)
    files = {}
    for line in lines.splitlines():
        if line.startswith("'"):
            _, name, _, digest = line.rsplit(maxsplit=3)
            if Path(name).name != name or not name.endswith(".deb") or not re.fullmatch(
                r"SHA256:[0-9a-f]{64}", digest
            ):
                raise ValueError(f"Unexpected APT archive metadata for {name}")
            files[name] = digest.removeprefix("SHA256:")
    return files


def verified(path, digest):
    if path.is_symlink() or not path.is_file():
        return False
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest() == digest


def prepare(root):
    for mirror in MIRRORS:
        try:
            apt(root, mirror, "update", limit=75)
            files = plan(root, mirror, RUNTIME + RENDER + BUILD)
            break
        except subprocess.CalledProcessError:
            if mirror == MIRRORS[-1]:
                raise
            print("::warning::Ubuntu index unavailable; trying the alternate mirror")
    (root / "mirror").write_text(mirror)
    checksum = hashlib.sha256("".join(sorted(files.values())).encode()).hexdigest()
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print(f"key=linux-qt-noble-v1-{checksum}", file=output)


def install(root, profile):
    cache = root / "packages"
    primary = (root / "mirror").read_text()
    # Builders seed the full set. Only focused tests need Mesa at runtime.
    packages = RUNTIME + {"runtime": [], "render": RENDER, "build": RENDER + BUILD}[profile]
    for mirror in sorted(MIRRORS, key=lambda url: url != primary):
        if mirror != primary:
            apt(root, mirror, "update", limit=75)
        files = plan(root, mirror, packages)
        # Keep restored files outside APT's archive directory. APT may skip
        # validating an already-present file if its size looks right.
        archives = Path(tempfile.mkdtemp(dir=root))
        archives.chmod(0o755)  # Allow APT's unprivileged download worker to traverse it.
        for name, digest in files.items():
            if verified(cache / name, digest):
                shutil.copyfile(cache / name, archives / name)
        print(f"Verified {len(list(archives.iterdir()))}/{len(files)} cached packages", flush=True)
        options = ["-o", f"Dir::Cache::archives={archives}", "install", *packages]
        try:
            apt(root, mirror, "--download-only", *options, limit=120)
            break
        except subprocess.CalledProcessError:
            if mirror != primary:
                raise
            print("::warning::Ubuntu download failed or too slow; trying the alternate mirror")
    # Only publish verified archives. Never restore package lists or installed state.
    if profile == "build":
        if cache.exists():
            cache.rename(root / "restored")
        cache.mkdir()
    for name, digest in files.items():
        if not verified(archives / name, digest):
            raise ValueError(f"Invalid downloaded package: {name}")
        if profile == "build":
            shutil.copyfile(archives / name, cache / name)
    apt(root, mirror, "--no-download", *options)


if __name__ == "__main__":
    root = Path(os.environ["RUNNER_TEMP"]) / "lyra-qt-apt"
    if sys.argv[1:] == ["plan"]:
        root.mkdir()
        prepare(root)
    elif len(sys.argv) == 3 and sys.argv[1] == "install":
        install(root, sys.argv[2])
    else:
        sys.exit("Expected plan or install <runtime|render|build>")
