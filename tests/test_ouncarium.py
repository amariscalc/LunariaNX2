import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import lunaria as l


class Bridge(unittest.TestCase):
    def setUp(self):
        self.report = {}
        self.args = SimpleNamespace(action="install", xapk=True, device="192.168.1.23", adb="adb", dpi=None)
        self.calls = []
        self.failure = False
        self.visible = True
        self.abi = "arm64-v8a"
        self.ready = "1"

    def fake(self, cmd, **kwargs):
        self.calls.append(cmd)
        if cmd[1] == "connect":
            return SimpleNamespace(returncode=0, stdout="connected")
        self.assertEqual(cmd[1:3], ["-s", "192.168.1.23:5555"])
        op = cmd[3:]
        result = {
            "get-state": "device",
            "shell getprop sys.boot_completed": self.ready,
            "shell getprop ro.product.cpu.abilist": self.abi,
            "shell getprop ro.build.version.sdk": "37",
            "shell wm density": "Physical density: 480\nOverride density: 320",
            "shell dumpsys activity activities": "topResumedActivity=ActivityRecord{abc u0 " +
                (l.PACKAGE if self.visible else "com.home") + "/.Main t14}",
        }.get(" ".join(op))
        if op[0] == "install-multiple":
            result = "Failure [INSTALL_FAILED_INVALID_APK]" if self.failure else "Success"
        if op[:3] == ["shell", "cmd", "package"]:
            result = l.PACKAGE + "/.App"
        if op[:3] == ["shell", "am", "start"]:
            result = "Status: ok\nComplete"
        self.assertIsNotNone(result)
        return SimpleNamespace(returncode=0, stdout=result)

    def simulate(self):
        with patch.object(l, "prepare"), patch.object(l.subprocess, "run", self.fake), patch.object(l.time, "sleep"):
            l.run(self.args, self.report, Path("folder with spaces"))

    def test_install(self):
        self.simulate()
        self.assertEqual(self.report["foreground_samples"], [True] * 3)
        self.assertEqual(self.report["selected"][-1], "config.xhdpi.apk")
        command = next(c for c in self.calls if "install-multiple" in c)
        self.assertEqual([Path(x).name for x in command[5:]], l.select(320))

    def test_open_only(self):
        self.args.action, self.args.xapk = "open", None
        self.simulate()
        self.assertFalse(any("install-multiple" in c for c in self.calls))

    def test_failure(self):
        self.failure = True
        with self.assertRaisesRegex(ValueError, "INSTALL_FAILED_INVALID_APK"):
            self.simulate()
        self.assertEqual(self.report["stage"], "install")

    def test_exit(self):
        self.visible = False
        with self.assertRaisesRegex(ValueError, "primer plano"):
            self.simulate()

    def test_wrong_abi(self):
        self.abi = "x86_64"
        with self.assertRaisesRegex(ValueError, "ARM64"):
            self.simulate()

    def test_starting(self):
        self.ready = "0"
        with self.assertRaisesRegex(ValueError, "arrancando"):
            self.simulate()

    def test_selection(self):
        self.assertEqual(l.select(480)[-1], "config.xxhdpi.apk")
        with self.assertRaises(ValueError):
            l.select(0)
        with self.assertRaises(ValueError):
            l.endpoint("192.168.1.23:70000")

    def test_bad_input(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            for names in (["../other.apk"], l.PROFILE):
                path = folder / "test.xapk"
                with ZipFile(path, "w") as archive:
                    for name in names:
                        archive.writestr(name, b"wrong")
                with self.assertRaises(ValueError):
                    l.prepare(path, folder)

if __name__ == "__main__":
    unittest.main()
