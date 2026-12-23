#!/usr/bin/env python3
"""Start SimulIDE with a circuit and check its text log.

Passes when every expected message appears and the program is still running a
few seconds later.
"""

import argparse
import re
import time
from pathlib import Path

from app import App, run_main

FAILURES = re.compile(
    r"Plugin FAILED|ERROR Creating Component|null (start|end)pin"
    r"|Files not found for|file doesn't exist|unrecognized argument")
SETTLE_SECONDS = 5


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--circuit", type=Path, required=True)
    parser.add_argument("--plugins", nargs="+", default=[],
                        help="names of the bundled plugins that must load")
    parser.add_argument("--timeout", type=float, default=90)
    args = parser.parse_args()

    expected = ["Circuit Loaded", "Firmware successfully loaded"]
    expected += [f'Plugin loaded: "(lib)?{re.escape(name)}"' for name in args.plugins]
    errors = []

    with App(args.exe, str(args.circuit.resolve())) as app:
        deadline = time.monotonic() + args.timeout
        missing = expected
        while missing and app.running() and time.monotonic() < deadline:
            time.sleep(0.5)
            missing = [e for e in expected if not re.search(e, app.log())]
        if not missing:
            time.sleep(SETTLE_SECONDS)
        if not app.running():
            errors.append(f"SimulIDE exited early with code {app.proc.returncode}")
        text = app.log()

    errors += [f"message not found: {e}" for e in missing]
    errors += [f"error in log: {line.strip()}" for line in text.splitlines()
               if FAILURES.search(line)]
    print("----- SimulIDE log -----", text, "------------------------", sep="\n")
    for error in errors:
        print("FAIL:", error)
    print("Smoke test", "FAILED" if errors else "passed")
    return 1 if errors else 0


if __name__ == "__main__":
    run_main(main)
