#!/usr/bin/env python3
"""Check the Linux launcher without starting a GUI or touching recent documents."""
import configparser
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main(entry):
    metadata = configparser.ConfigParser(interpolation=None, delimiters=('=',))
    metadata.optionxform = str
    metadata.read(entry, encoding='utf-8')
    fields = metadata['Desktop Entry']
    if fields['Icon'] != entry.stem or 'application/pdf' not in fields['MimeType'].split(';'):
        raise ValueError('Expected the installed LyraReader icon and PDF association')
    if fields['Exec'] != 'LyraReader %F':
        raise ValueError('The launcher must pass a list of local paths in a single invocation')
    gio = shutil.which('gio')
    if not gio:
        print('Skipping GIO argument expansion: gio is unavailable')
        return 77
    with tempfile.TemporaryDirectory() as directory:
        scratch = Path(directory)
        # A recorder in place of the application makes the number of processes,
        # argument boundaries and order observable even on a headless runner.
        recorder = scratch / 'LyraReader'
        recorder.write_text('#!/usr/bin/env python3\nimport json, sys\nprint(json.dumps(sys.argv[1:]))\n',
                            encoding='utf-8')
        recorder.chmod(0o700)
        env = dict(HOME=directory, LC_ALL='C.UTF-8', XDG_RUNTIME_DIR=directory,
                   PATH=os.pathsep.join((directory, str(Path(sys.executable).parent), os.defpath)),
                   DBUS_SESSION_BUS_ADDRESS='unix:path=' + str(scratch / 'no-session'))
        files = [str(scratch / name) for name in ('one #50%.pdf', 'two & γ.pdf')]
        for path in files:
            Path(path).touch()
        for paths in ([], files[:1], files):
            launch = subprocess.run([gio, 'launch', entry, *paths], env=env, check=True,
                                    stdout=subprocess.PIPE, text=True, timeout=10)
            calls = [json.loads(line) for line in launch.stdout.splitlines()]
            if calls != [paths]:
                raise ValueError(f'Expected one launch with {paths!r}, got {calls!r}')
    return 0


if __name__ == '__main__':
    sys.exit(main(Path(sys.argv[1]).resolve()))
