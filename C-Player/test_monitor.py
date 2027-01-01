"""From the Winamp build directory, compare the two builds in memory."""
import hashlib
from pathlib import Path
import subprocess
import tempfile


def check():
    core = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="mfm-snapshot-") as tmp:
        exe = Path(tmp) / "monitor.exe"
        cc = ["cl", "/nologo", "/std:c11", "/Gd", "/O2", "/W4", "/WX", "/utf-8",
              "/MT", "/fp:precise", "/I" + str(Path.cwd()), "/Fe:" + str(exe),
              "/Fo" + str(exe.with_suffix(".obj"))]
        for listening in (False, True):
            options = ["/DMFM_LISTENING"] if listening else []
            results = []
            for monitor in (False, True):
                flags = ["/DMFM_MONITOR"] if monitor else []
                subprocess.run(cc + options + flags + [core / "test_monitor.c"], check=True)
                results.append(subprocess.check_output([exe]))
            if not results[0] or results[0] != results[1]:
                raise RuntimeError("Monitor changed the audio")
            mode = "listening" if listening else "strict"
            print(mode, "monitor PCM+mix OK", len(results[0]), hashlib.sha256(results[0]).hexdigest())


if __name__ == "__main__":
    check()
