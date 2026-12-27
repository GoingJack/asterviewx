"""Run on isolated CI desktops only. Exercise the packaged program, not the build tree."""

import filecmp
import os
from pathlib import Path
import subprocess
import sys
import time

exe = Path(sys.argv[1]).resolve(strict=True)
if sys.platform == "darwin":
    speech = exe.parent.parent / "Resources/speech"
elif sys.platform == "win32":
    speech = exe.parent / "speech"
else:
    speech = exe.parent.parent / "share/asterviewx/speech"

# Check the extracted/installed payload against the verified build inputs.
models = list(speech.glob("ggml-*-q5_1.bin"))
if len(models) != 1 or not (speech / "LICENSE-whisper.txt").stat().st_size:
    raise SystemExit("Expected one bundled speech model and its license")
source = Path(__file__).resolve().parents[2] / "third_party/speech"
for model in (models[0], speech / "ggml-silero-v6.2.0.bin"):
    if not filecmp.cmp(source / model.name, model, shallow=False):
        raise SystemExit(f"Packaged speech model differs from build input: {model}")

env = os.environ.copy()
for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "VLC_PLUGIN_PATH",
            "DYLD_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH", "LD_LIBRARY_PATH"):
    env.pop(key, None)
if sys.platform == "win32":
    system = Path(os.environ["SystemRoot"])
    env["PATH"] = os.pathsep.join(map(str, (system / "System32", system)))
    ocr = exe.parent / "ocr"
    for required in ("doc/LICENSE", "doc/AUTHORS", "doc/leptonica-license.txt",
                     "tessdata/LICENSE", "tessdata/chi_sim.traineddata", "tessdata/eng.traineddata"):
        if not (ocr / required).stat().st_size:
            raise SystemExit(f"Empty OCR component: {required}")
    languages = subprocess.check_output(
        [ocr / "tesseract.exe", "--list-langs", "--tessdata-dir", "tessdata"],
        env=env, cwd=ocr, timeout=10, text=True
    ).splitlines()
    if not {"chi_sim", "eng"}.issubset(languages):
        raise SystemExit("Packaged OCR language models unavailable")

# A successful second launch means the first window's event loop responded.
with subprocess.Popen([exe], env=env) as primary:
    try:
        time.sleep(3)
        if primary.poll() is not None:
            raise SystemExit(f"Startup failed ({primary.returncode})")
        subprocess.run([exe], check=True, timeout=20, env=env)
        if primary.poll() is not None:
            raise SystemExit("Primary window exited during relaunch")
    finally:
        if primary.poll() is None:
            primary.terminate()
            try:
                primary.wait(timeout=5)
            except subprocess.TimeoutExpired:
                primary.kill()
print("Packaged application started and accepted a second launch.")
