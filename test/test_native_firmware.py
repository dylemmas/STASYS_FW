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


@unittest.skipUnless(CXX, "Install g++ or clang++ for the native calibration checks")
class NativeCalibrationTests(unittest.TestCase):
    def test_calibration_protocol_and_persistence(self):
        with tempfile.TemporaryDirectory() as tmp:
            temp = Path(tmp)
            headers = ("esp_err.h", "esp_log.h", "esp_system.h", "nvs.h", "nvs_flash.h",
                       "freertos/FreeRTOS.h", "freertos/task.h", "freertos/queue.h",
                       "driver/gpio.h", "driver/i2c_master.h", "esp_adc/adc_oneshot.h")
            for name in headers:
                header = temp / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text('#include "calibration_mock.h"\n', encoding="utf-8")
            exe = temp / "calibration_checks.exe"
            subprocess.run([
                CXX, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                f"-I{temp}", "-Itest/native", "-Icomponents/shot_detector",
                "-Icomponents/sensors", "-Icomponents/system_config",
                *[f"-Icomponents/{name}/include" for name in
                  ("stasys_cal", "stasys_cmd", "stasys_proto", "stasys_session")],
                "components/stasys_cal/stasys_cal.cpp",
                "components/stasys_cmd/stasys_cmd.cpp",
                "components/stasys_proto/stasys_proto.cpp",
                "components/stasys_session/stasys_session.cpp",
                "test/native/calibration_checks.cpp", "-o", str(exe),
            ], check=True, cwd=ROOT)
            subprocess.run([exe], check=True)
