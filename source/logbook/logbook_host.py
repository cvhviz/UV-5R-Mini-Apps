#!/usr/bin/env python3
"""LOGBOOK's record, dupes and clock on the PC: builds logbook_host.c with logcore.c (the app's own file) and runs it.

    python3 logbook_host.py            (CC=... for another compiler; on macOS clang is used as it is)
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    cc = os.environ.get('CC', 'gcc' if sys.platform != 'darwin' else 'clang')
    out = os.path.join(HERE, 'logbook_host.out' + ('.exe' if os.name == 'nt' else ''))   # removed after the run
    flags = ['-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wconversion', '-Wno-sign-conversion']
    subprocess.run([cc, *flags, os.path.join(HERE, 'logbook_host.c'), os.path.join(HERE, 'logcore.c'), '-o', out],
                   check=True)
    try:
        r = subprocess.run([out], capture_output=True, text=True)
    finally:
        os.remove(out)
    print(r.stdout.rstrip())
    if r.returncode and not r.stdout.strip().endswith('failed'):
        print(r.stderr.rstrip() or f'logbook_host: ended with {r.returncode}')
    return r.returncode


if __name__ == '__main__':
    sys.exit(main())
