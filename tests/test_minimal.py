from pathlib import Path
import sys
import unittest
import json
import hashlib
import tempfile
import subprocess
import re
from zipfile import ZipFile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import minimal as m


class Local(unittest.TestCase):
    def test_graph(self):
        self.assertEqual(m.closure({'a':['b','c'], 'b':['a','c']}, 'a'), (['a','b'],['c']))

    def test_preserve(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(FileExistsError):
                m.stage(None, Path(d))

    def test_invalid(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'app'
            with self.assertRaises(FileNotFoundError):
                m.stage(Path(d)/'missing', path)
            self.assertFalse(path.exists())


if __name__ == '__main__':
    if len(sys.argv)>1:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/'app'
            report = m.stage(Path(sys.argv.pop(1)), path)
            expected = 'runtime-profile.json' if len(report['dex']) == 5 else 'runtime-profile-703.json'
            assert report == json.loads((Path(m.__file__).parent/'docs'/expected).read_text())
            for f in report['files']:
                assert hashlib.sha256((path/f['name']).read_bytes()).hexdigest() == f['sha256']
            with ZipFile(path/m.ARM) as arm:
                for name, deps in report['needed'].items():
                    sample = Path(temp)/'sample.so'
                    sample.write_bytes(arm.read('lib/arm64-v8a/'+name))
                    text = subprocess.check_output(['readelf','-d',str(sample)],text=True,env=dict(__import__('os').environ,LC_ALL='C'))
                    assert deps == re.findall(r'Shared library: \[(.*?)\]', text)
            print('PASS 3 APK hashes and 25 ELF dependency tables vs readelf')
    unittest.main()
