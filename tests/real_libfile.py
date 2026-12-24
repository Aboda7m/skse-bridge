"""Address Library file writer against the real 1.6.1170 library (read in place).

tests/build/libfile_test --write re-encodes the installed versionlib-1-6-1170-0.bin with src/libfile.cpp. The copy must
hold exactly the same ID -> offset table when read by tools/compare_address_library.py, the reader the other tools use.

Usage: python tests/real_libfile.py <libfile_test binary>
Skips (exit 0) when the library is not present: it is not part of the repository.
"""
import os, subprocess, sys, tempfile

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
LIB = os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-1-6-1170-0.bin')


def main():
    if not os.path.exists(LIB):
        print('real_libfile: Address Library file not found, skipped')
        return 0
    from compare_address_library import load  # noqa: E402
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, 'copy.bin')
        info = subprocess.run([sys.argv[1], '--write', out, LIB], capture_output=True, text=True, check=True).stdout.strip()
        a, b = load(LIB), load(out)
    ok = a[0] == b[0] == 2 and tuple(a[1]) == tuple(b[1]) and a[2] == b[2]
    print('%s  re-encoded 1.6.1170 library reads back as the same table (%s)' % ('ok  ' if ok else 'FAIL', info))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
