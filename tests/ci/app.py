"""Start SimulIDE with an isolated configuration and collect its text log.

Standard library only; works on Linux and Windows.
"""

import os
import shutil
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

WINDOWS = os.name == "nt"


class App:
    """Context manager for one SimulIDE process."""

    def __init__(self, exe: Path, *args: str, env=None):
        self.command = [str(Path(exe).resolve()), *args]
        self.env = {**os.environ, **(env or {})}
        self._tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.tmp = Path(self._tmp.name)
        self.config = self._isolated_config()
        self.log_path = self.tmp / "simulide.log"
        self.proc = None

    def _isolated_config(self) -> Path:
        if WINDOWS:
            # Qt asks Windows for this path and ignores the environment, so it
            # cannot be redirected. Only touch it on a disposable CI machine.
            if not os.environ.get("CI"):
                sys.exit("Refusing to use the real %APPDATA% outside CI")
            config = Path(os.environ["APPDATA"]) / "simulide"
            shutil.rmtree(config, ignore_errors=True)
        else:
            self.env.update(HOME=str(self.tmp),
                            XDG_DATA_HOME=str(self.tmp / "share"),
                            XDG_CONFIG_HOME=str(self.tmp / "config"),
                            XDG_CACHE_HOME=str(self.tmp / "cache"))
            config = self.tmp / "share" / "simulide"
        config.mkdir(parents=True, exist_ok=True)
        (config / "simulide.ini").write_text("[General]\nautoUpdt=0\n")
        if plugins := os.environ.get("SIMULIDE_TEST_PLUGINS"):   # For a SimulIDE without bundled plugins
            shutil.copytree(plugins, config / "data", dirs_exist_ok=True)
        return config

    def __enter__(self):
        with open(self.log_path, "wb") as log:
            self.proc = subprocess.Popen(
                self.command, stdin=subprocess.DEVNULL, stdout=log,
                stderr=subprocess.STDOUT, env=self.env, cwd=self.tmp,
                start_new_session=not WINDOWS)
        return self

    def __exit__(self, *exc):
        if self.running():
            if WINDOWS:
                self.proc.kill()
            else:
                os.killpg(self.proc.pid, signal.SIGKILL)   # AppImages start a child process
        self.proc.wait(timeout=10)
        self._tmp.cleanup()

    def running(self) -> bool:
        return self.proc.poll() is None

    def log(self) -> str:
        return self.log_path.read_text(encoding="utf-8", errors="replace")


def run_main(main) -> None:
    """Run main() and exit with its result.

    On Windows, SimulIDE sends its log to the parent's console when there is
    one, which bypasses the redirection to a file. So the script starts itself
    again in a process that has no console.
    """
    if not WINDOWS or os.environ.get("SIMULIDE_TEST_NO_CONSOLE"):
        sys.exit(main())
    with tempfile.TemporaryFile() as out:
        code = subprocess.call(
            [sys.executable, *sys.argv], stdin=subprocess.DEVNULL,
            stdout=out, stderr=subprocess.STDOUT,
            env={**os.environ, "PYTHONIOENCODING": "utf-8", "SIMULIDE_TEST_NO_CONSOLE": "1"},
            creationflags=subprocess.DETACHED_PROCESS)
        out.seek(0)
        sys.stdout.buffer.write(out.read())
        sys.stdout.flush()
    sys.exit(code)
