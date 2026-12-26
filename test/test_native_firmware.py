"""Run actual ESP-IDF-independent C++ paths with a desktop C++ compiler."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CXX = shutil.which("g++") or shutil.which("clang++")


@unittest.skipUnless(CXX, "Install g++ or clang++ for the native firmware checks")
class NativeFirmwareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.exe = Path(tmp.name) / "firmware_checks.exe"
        subprocess.run([
            CXX, "-std=c++17", "-Wall", "-Wextra",
            "-Itest/native", "-Icomponents/shot_detector",
            "-Icomponents/stasys_session/include", "-Icomponents/stasys_proto/include",
            "components/stasys_session/stasys_session.cpp",
            "components/stasys_proto/stasys_proto.cpp",
            "test/native/firmware_checks.cpp", "-o", str(cls.exe),
        ], check=True, cwd=ROOT)

    def test_session_counts(self):
        subprocess.run([self.exe, "counts"], check=True)

    def test_session_duration(self):
        subprocess.run([self.exe, "duration"], check=True)

    def test_framed_protocol(self):
        subprocess.run([self.exe, "frames"], check=True)
