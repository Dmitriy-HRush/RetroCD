"""Check a completed OUT or OUT/Diag on a modern host (no deletion).

Pass the copied package root and the intended platform family/families.
Unknown files fail validation, rather than silently deleting user data.
The nested OUT/Diag tree is intentionally separate from retail validation.
"""
from pathlib import Path
import argparse
import tempfile

COMMON = {'retrocd.exe', 'install.exe', 'uninstall.exe', 'readme_en.txt',
          'readme_ru.txt', 'license', 'third_party_notices.md'}
WIN9X = {p+'/'+name for p in ('win95', 'win98')
         for name in ('rcdbus.sys', 'rcdprt.pdr', 'rcdbus.inf', 'rcdprt.inf')}
NT = {'winnt/'+name for name in ('rcdfile.sys', 'rcdnt.sys', 'rcdntctl.sys')}


def check(root, platform, diag=False, gui=False):
    wanted = COMMON | (WIN9X if platform in ('98', 'all') else set()) | (NT if platform in ('nt', 'all') else set())
    if diag:
        wanted.add('retrocd_diag.exe')
    if gui:
        wanted.add('retrocdgui.exe')
    found = {}
    for path in root.rglob('*'):
        if not path.is_file():
            continue
        rel = path.relative_to(root).as_posix().lower()
        if not diag and rel.startswith('diag/'):
            continue
        if rel in found:
            raise ValueError('duplicate (case-insensitive): '+rel)
        found[rel] = path
    missing, extra = wanted-found.keys(), found.keys()-wanted
    if missing or extra:
        raise ValueError('missing: %s; unexpected: %s' % (sorted(missing), sorted(extra)))
    if any(not path.stat().st_size for path in found.values()):
        raise ValueError('empty package file')
    if diag and found['retrocd.exe'].read_bytes() != found['retrocd_diag.exe'].read_bytes():
        raise ValueError('diag CLI alias differs from RetroCD.exe')
    return len(found)


def selftest():
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        def put(name, data=b'fixture'):
            p = root/name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        def reject(*args):
            try:
                check(root, *args)
            except ValueError:
                return
            raise AssertionError('invalid package accepted')
        for p in COMMON | WIN9X | NT | {'retrocdgui.exe'}:
            put(p)
        put('diag/retrocd_diag.exe')
        assert check(root, 'all', gui=True) == 19
        put('retrocd_diag.exe'); reject('all', False, True)
        (root/'retrocd_diag.exe').unlink()
        put('winnt/old.sys'); reject('all', False, True)
        (root/'winnt/old.sys').unlink()
        (root/'winnt/rcdnt.sys').unlink(); reject('all', False, True)
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        for p in COMMON | NT | {'retrocd_diag.exe'}:
            put(p)
        assert check(root, 'nt', True) == 11
        put('retrocd_diag.exe', b'wrong'); reject('nt', True)
        put('retrocd_diag.exe'); put('winnt/rcdfile.sys', b''); reject('nt', True)
    print('PACKAGE CHECK SELFTEST PASS (7 cases)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', nargs='?', type=Path)
    parser.add_argument('--platform', choices=('98', 'nt', 'all'))
    parser.add_argument('--diag', action='store_true')
    parser.add_argument('--gui', action='store_true')
    parser.add_argument('--selftest', action='store_true')
    args = parser.parse_args()
    if args.selftest:
        selftest()
    else:
        if args.directory is None or args.platform is None:
            parser.error('directory and --platform required')
        try:
            count = check(args.directory, args.platform, args.diag, args.gui)
        except ValueError as exc:
            parser.exit(1, 'PACKAGE FAIL: %s\n' % exc)
        print('PACKAGE PASS (%d files; manifest and diagnostic alias only)' % count)
