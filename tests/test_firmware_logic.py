import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class FirmwareLogicTest(unittest.TestCase):
    def test_host_firmware_logic(self):
        compiler = shutil.which("cl") or shutil.which("g++") or shutil.which("clang++")
        if not compiler:
            self.skipTest("C++ compiler missing; use an MSVC Developer Prompt or install GCC/Clang")
        root = Path(__file__).resolve().parents[1]
        inputs = [root / file for file in (
            "tests/firmware_logic.cpp", "src/alarm.cpp", "src/settings.cpp", "src/http_request.cpp",
            "src/rgb_control.cpp"
        )]
        with tempfile.TemporaryDirectory(prefix="esp-clock-test-") as temp:
            binary = Path(temp) / ("firmware-test.exe" if os.name == "nt" else "firmware-test")
            if Path(compiler).stem.lower() == "cl":
                flags = ["/nologo", "/std:c++14", "/EHsc", "/W4", "/WX", f"/I{root / 'include'}", f"/Fe:{binary}"]
            else:
                flags = ["-std=c++14", "-Wall", "-Wextra", "-Werror", "-I", root / "include", "-o", binary]
            subprocess.run([compiler, *flags, *inputs], cwd=temp, check=True)
            subprocess.run([binary], cwd=temp, check=True)


if __name__ == "__main__":
    unittest.main()
