#!/usr/bin/env python3
"""Start SimulIDE with a plugin and a circuit, and check its text log.

Passes when every expected message appears and the program is still running a
few seconds later. Standard library only; works on Linux and Windows.
"""

import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

WINDOWS = os.name == "nt"
FAILURES = re.compile(
    r"Plugin FAILED|ERROR Creating Component|null (start|end)pin"
    r"|Files not found for|file doesn't exist|unrecognized argument")
SETTLE_SECONDS = 5


def config_dir(tmp: Path, env: dict) -> Path:
    """SimulIDE's config folder, isolated from any real user configuration."""
    if WINDOWS:
        # Qt asks Windows for this path and ignores the environment, so it
        # cannot be redirected. Only touch it on a disposable CI machine.
        if not os.environ.get("CI"):
            sys.exit("Refusing to use the real %APPDATA% outside CI")
        return Path(os.environ["APPDATA"]) / "simulide"
    env.update(HOME=str(tmp),
               XDG_DATA_HOME=str(tmp / "share"),
               XDG_CONFIG_HOME=str(tmp / "config"),
               XDG_CACHE_HOME=str(tmp / "cache"))
    return tmp / "share" / "simulide"


def stop(proc: subprocess.Popen) -> None:
    if proc.poll() is not None:
        return
    if WINDOWS:
        proc.kill()
    else:
        os.killpg(proc.pid, signal.SIGKILL)   # the AppImage starts a child process
    proc.wait(timeout=10)


def run(args: argparse.Namespace) -> int:
    expected = ["Circuit Loaded", "Firmware successfully loaded"]
    expected += [f"Plugin loaded: .*{re.escape(p.name.split('.')[0])}" for p in args.plugin]

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp_name:
        tmp = Path(tmp_name)
        env = dict(os.environ)
        config = config_dir(tmp, env)
        # SimulIDE loads any plugin found in <config>/data at startup
        (config / "data").mkdir(parents=True, exist_ok=True)
        (config / "simulide.ini").write_text("[General]\nautoUpdt=0\n")
        for plugin in args.plugin:
            shutil.copy(plugin, config / "data")

        log_path = tmp / "simulide.log"
        with open(log_path, "wb") as log:
            proc = subprocess.Popen(
                [str(args.exe.resolve()), str(args.circuit.resolve())],
                stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                env=env, cwd=tmp, start_new_session=not WINDOWS)

        def read_log() -> str:
            return log_path.read_text(encoding="utf-8", errors="replace")

        errors = []
        try:
            deadline = time.monotonic() + args.timeout
            missing = expected
            while missing and proc.poll() is None and time.monotonic() < deadline:
                time.sleep(0.5)
                text = read_log()
                missing = [e for e in expected if not re.search(e, text)]
            if not missing:
                time.sleep(SETTLE_SECONDS)
            if proc.poll() is not None:
                errors.append(f"SimulIDE exited early with code {proc.returncode}")
            errors += [f"message not found: {e}" for e in missing]
        finally:
            stop(proc)

        text = read_log()
        errors += [f"error in log: {line.strip()}" for line in text.splitlines()
                   if FAILURES.search(line)]

    print("----- SimulIDE log -----")
    print(text)
    print("------------------------")
    for error in errors:
        print("FAIL:", error)
    print("Smoke test", "FAILED" if errors else "passed")
    return 1 if errors else 0


def rerun_without_console() -> int:
    """Run this script again in a process that has no console.

    On Windows, SimulIDE sends its log to the parent's console when there is
    one, which bypasses the redirection to a file.
    """
    with tempfile.TemporaryFile() as out:
        code = subprocess.call(
            [sys.executable, __file__, "--no-console", *sys.argv[1:]],
            stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
            env={**os.environ, "PYTHONIOENCODING": "utf-8"},
            creationflags=subprocess.DETACHED_PROCESS)
        out.seek(0)
        sys.stdout.buffer.write(out.read())
        sys.stdout.flush()
    return code


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--circuit", type=Path, required=True)
    parser.add_argument("--plugin", type=Path, action="append", default=[])
    parser.add_argument("--timeout", type=float, default=90)
    parser.add_argument("--no-console", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if WINDOWS and not args.no_console:
        return rerun_without_console()
    return run(args)


if __name__ == "__main__":
    sys.exit(main())
