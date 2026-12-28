#!/usr/bin/env python3
"""RANGE's packets on the PC (rangepkt_host.c with rangepkt.c): encode and decode, the CRC, damaged packets refused, the
sequence, level and tag fields, the call sign, S units, names that are no call sign. Needs a host C compiler (gcc or cc;
on macOS: ../toolchain/hostcc first on PATH, or Apple's cc).

    python3 rangepkt_host.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('cc')
    if not cc:
        print('no C compiler')
        return 2
    out = tempfile.mkdtemp(prefix='rangepkt_')
    exe = os.path.join(out, 'rangepkt_host')
    subprocess.run([cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', HERE,
                    os.path.join(HERE, 'rangepkt_host.c'), os.path.join(HERE, 'rangepkt.c'), '-o', exe], check=True)
    r = subprocess.run([exe], capture_output=True, text=True)
    print(r.stdout.rstrip())
    return r.returncode


if __name__ == '__main__':
    sys.exit(main())
