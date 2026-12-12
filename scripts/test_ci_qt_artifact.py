"""Runtime bundles preserve executable bits and fail before publishing corrupt inputs."""
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

import ci_qt_artifact as bundle


class ArtifactChecks(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="qt-bundle-test-")
        self.addCleanup(self.directory.cleanup)
        self.home = Path(self.directory.name)
        self.root = self.home / "source"
        self.root.mkdir()
        for name in bundle.FIXED:
            p = self.root / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(name.encode())
        (self.root/(bundle.BUILD+'LyraReader')).chmod(0o755)
        (self.root/(bundle.BUILD+'LyraReaderChecks')).chmod(0o755)
        for name in [bundle.INSTALL+'bin/LyraReader', bundle.BUILD+'fixtures/qt-nine-pages.pdf']:
            p=self.root/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b'owned fixture')
            if name.endswith('LyraReader'):p.chmod(0o755)
        (self.root/'build/ci-qt/function-plan.json').write_text(json.dumps({
            'source_commit':'a'*40,'qt_version':'6.10.2',
            'binary_sha256':bundle.digest(self.root/(bundle.BUILD+'LyraReaderChecks'))}))
        self.archive=self.home/'bundle.tar.gz'
        self.patcher=patch.object(bundle,'commit',return_value='a'*40)
        self.patcher.start();self.addCleanup(self.patcher.stop)
        bundle.pack(self.root,self.archive,'6.10.2')
        self.target=self.home/'target';self.target.mkdir()

    def rewrite(self, modifier):
        output=self.home/'changed.tar.gz'
        with tarfile.open(self.archive,'r:gz') as source,tarfile.open(output,'w:gz') as target:
            items=[(m,source.extractfile(m).read()) for m in source]
            for member,data in modifier(items):
                member.size=len(data)
                target.addfile(member,io.BytesIO(data))
        return output

    def test_complete_bundle_preserves_bytes_and_executable_permissions(self):
        bundle.unpack(self.target,self.archive,'6.10.2')
        manifest=json.loads((self.root/bundle.MANIFEST).read_text())
        for row in manifest['files']:
            a,b=self.root/row['path'],self.target/row['path']
            self.assertEqual(a.read_bytes(),b.read_bytes())
            self.assertEqual(a.stat().st_mode & 0o777,b.stat().st_mode & 0o777)

    def test_corruption_missing_members_modes_and_identity_fail_without_publication(self):
        def corrupt(items):
            return [(m,b'changed' if m.name.endswith('/LyraReaderChecks') else d) for m,d in items]
        def remove(items):return [(m,d) for m,d in items if not m.name.endswith('/LyraReaderChecks')]
        def mode(items):
            for m,d in items:
                if m.name.endswith('/LyraReaderChecks'):m.mode=0o644
            return items
        for mutate in (corrupt,remove,mode,lambda items:items+[items[-1]]):
            with self.subTest(mutate=mutate),self.assertRaises(ValueError):
                bundle.unpack(self.target,self.rewrite(mutate),'6.10.2')
            self.assertFalse((self.target/(bundle.BUILD+'LyraReader')).exists())
        with self.assertRaises(ValueError):bundle.unpack(self.target,self.archive,'6.8.3')
        with patch.object(bundle,'commit',return_value='b'*40),self.assertRaises(ValueError):
            bundle.unpack(self.target,self.archive,'6.10.2')

    def test_archive_escape_and_symbolic_links_are_refused(self):
        def escape(items):
            info=tarfile.TarInfo('../escape');return [(info,b'x')]+items
        def symlink(items):
            info=tarfile.TarInfo(bundle.BUILD+'link');info.type=tarfile.SYMTYPE;info.linkname='../escape'
            return [(info,b'')]+items
        for mutate in (escape,symlink):
            with self.assertRaises(ValueError):bundle.unpack(self.target,self.rewrite(mutate),'6.10.2')
        self.assertFalse((self.home/'escape').exists())

    def test_size_limits_and_destination_links_fail_before_publish(self):
        with patch.object(bundle,'MAX_BYTES',1),self.assertRaises(ValueError):
            bundle.unpack(self.target,self.archive,'6.10.2')
        elsewhere=self.home/'outside';elsewhere.mkdir();(self.target/'vendor').symlink_to(elsewhere,target_is_directory=True)
        with self.assertRaises(ValueError):bundle.unpack(self.target,self.archive,'6.10.2')
        self.assertFalse(any(elsewhere.iterdir()))
        self.assertFalse((self.target/(bundle.BUILD+'LyraReader')).exists())


if __name__ == '__main__':
    unittest.main()
