#!/usr/bin/env python3
r"""Build and run tests/same_host.c: the SAME decoder (samedec.c) on alerts made here at 24 kHz, as HEAR gives them.

    python tests/same_host.py                  the checks
    python tests/same_host.py --wav FILE       one tornado warning as a WAV, for tests/same_emu.mjs

Needs a host gcc (MSYS2 mingw64 on Windows: put C:\msys64\mingw64\bin on PATH).
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    out = os.path.join(HERE, 'build')
    os.makedirs(out, exist_ok=True)
    exe = os.path.join(out, 'same_host.exe' if os.name == 'nt' else 'same_host')
    env = dict(os.environ, TMPDIR=out, TEMP=out, TMP=out)
    r = subprocess.run(['gcc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', os.path.join(HERE, 'tests', 'same_host.c'),
                        '-lm', '-o', exe], env=env, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        print('FAIL: same_host.c did not build')
        return 1
    return subprocess.run([exe] + sys.argv[1:], env=env).returncode


if __name__ == '__main__':
    sys.exit(main())
