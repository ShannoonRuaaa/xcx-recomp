"""The Mbed TLS files in deps/mbedtls that the co-op pair link (runtime/coop_link.c) is built with: the include
directories, the units to compile, and the check of every file against its pin. tools/build_game.py and
tests/coop_link_test.py use it.

    python tools/mbedtls_units.py                   download the release named in pins.json and compare the files with it
    python tools/mbedtls_units.py --archive FILE    compare with a release archive on disk instead

The archive is checked against the SHA-256 in pins.json before anything is read from it. That hash comes from the
sha256sum file Mbed TLS publishes beside the release, and a reviewer compares it with theirs when it changes.
"""
import argparse
import hashlib
import io
import json
import shutil
import sys
import tarfile
import urllib.request
from pathlib import Path

DEP = Path(__file__).resolve().parent.parent / 'deps' / 'mbedtls'
# DEP first: its mbedtls/mbedtls_config.h is the configuration, and the library's own is not copied.
URL = 'https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-{v}/mbedtls-{v}.tar.bz2'
INCLUDES = [DEP, DEP / 'pristine' / 'include']


def check_pins():
    """Every pinned file has its hash and no unpinned file sits beside them; raises ValueError otherwise."""
    pins = json.loads((DEP / 'pins.json').read_text(encoding='utf-8'))
    for name, digest in pins['files'].items():
        path = DEP / name
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f'Mbed TLS pin mismatch: {name}')
    extra = {p.relative_to(DEP).as_posix() for p in (DEP / 'pristine').rglob('*') if p.is_file()} - set(pins['files'])
    if extra:
        raise ValueError(f'Mbed TLS files without a pin: {", ".join(sorted(extra))}')


def units():
    """The library's C files, all of those copied."""
    check_pins()
    return sorted((DEP / 'pristine' / 'library').glob('*.c'))


def copy_license(licenses):
    """Mbed TLS's licence into a release's licenses/."""
    Path(licenses).mkdir(parents=True, exist_ok=True)
    shutil.copy2(DEP / 'LICENSE', Path(licenses) / 'mbedtls-LICENSE.txt')


def compare(archive):
    """Every copied file against the release archive (its bytes); raises ValueError when one differs."""
    check_pins()
    pins = json.loads((DEP / 'pins.json').read_text(encoding='utf-8'))
    got = hashlib.sha256(archive).hexdigest()
    if got != pins['archive_sha256']:
        raise ValueError(f'the archive has SHA-256 {got}, pins.json says {pins["archive_sha256"]}')
    top = f'mbedtls-{pins["version"]}/'
    want = {top + name.removeprefix('pristine/'): name for name in pins['files']}
    with tarfile.open(fileobj=io.BytesIO(archive), mode='r:bz2') as tar:
        for m in tar:
            name = want.get(m.name)
            if name and m.isfile():
                if tar.extractfile(m).read() != (DEP / name).read_bytes():
                    raise ValueError(f'{name}: differs from the release')
                del want[m.name]
    if want:
        raise ValueError(f'{next(iter(want.values()))}: not in the release')
    print(f'{len(pins["files"])} files match Mbed TLS {pins["version"]} byte for byte')


def main():
    ap = argparse.ArgumentParser(description='Compares deps/mbedtls with Mbed TLS\'s own release.')
    ap.add_argument('--archive', type=Path, help='a release archive on disk (default: download it)')
    args = ap.parse_args()
    try:
        if args.archive:
            data = args.archive.read_bytes()
        else:
            url = URL.format(v=json.loads((DEP / 'pins.json').read_text(encoding='utf-8'))['version'])
            print(f'downloading {url}')
            request = urllib.request.Request(url, headers={'User-Agent': 'xcx-pins-check'})
            with urllib.request.urlopen(request, timeout=120) as r:
                data = r.read(64 << 20)
        compare(data)
    except (OSError, ValueError, tarfile.TarError) as e:
        sys.exit(str(e))


if __name__ == '__main__':
    main()
