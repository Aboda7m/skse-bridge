"""Where the reference binaries (game executables, SKSE) are on this machine.

They used to live in example-sources/ inside the repository; they now sit in a shared References folder next to the
projects (D:\\Dev\\sksedev\\References). Searched in this order: $SKB_REFERENCES, example-sources/, ../../References,
../References. Nothing is copied.
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def roots():
    out = []
    if os.environ.get('SKB_REFERENCES'):
        out.append(os.environ['SKB_REFERENCES'])
    out += [os.path.join(ROOT, 'example-sources'),
            os.path.normpath(os.path.join(ROOT, '..', '..', 'References')),
            os.path.normpath(os.path.join(ROOT, '..', 'References'))]
    return out


def ref(*parts):
    """First existing <root>/<parts>; the example-sources path when none exists (callers then skip)."""
    for r in roots():
        p = os.path.join(r, *parts)
        if os.path.exists(p):
            return p
    return os.path.join(ROOT, 'example-sources', *parts)
