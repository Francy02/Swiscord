#!/usr/bin/env python3
"""Runs all the tests, or the ones named: python3 tests/run.py chat panel"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
tests = [HERE / f"test_{name}.py" for name in sys.argv[1:]] or sorted(HERE.glob("test_*.py"))


def run(test):
    return test, subprocess.run([sys.executable, str(test)], capture_output=True, text=True)


failed = 0
with ThreadPoolExecutor(os.cpu_count()) as pool:
    for test, result in pool.map(run, tests):
        print("ok    " if result.returncode == 0 else "FAILED", test.stem[5:])
        if result.returncode:
            failed += 1
            print(result.stdout[-2000:] + result.stderr[-4000:])
sys.exit(f"{failed} failed" if failed else 0)
