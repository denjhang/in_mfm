"""Package the tested Win32 build and generate hashes for both downloads."""
from hashlib import sha256
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo
import argparse
import csv

ROOT = Path(__file__).resolve().parent
VERSION = '1.3.0'


def package(out):
    dll = (ROOT / 'Winamp-Input/build/in_mfm.dll').read_bytes()
    offset = int.from_bytes(dll[60:64], 'little')
    if dll[:2] != b'MZ' or dll[offset:offset+6] != b'PE\0\0\x4c\x01':
        raise ValueError('Expected an x86 PE image')
    if f'MFMP Input v{VERSION} (procedural)'.encode() not in dll:
        raise ValueError('Unexpected instrument set or version')
    if sha256(dll).hexdigest() != (ROOT / 'tests/dll.sha256').read_text('ascii').split()[0]:
        raise ValueError('DLL differs from the measured release build')
    with (ROOT / 'tests/levels.csv').open(encoding='ascii') as f:
        rows = list(csv.DictReader(f))
    if len({row['source_sha256'] for row in rows}) != 572 or any(
            not int(r['sample_peak']) or int(r['clipped_samples']) for r in rows):
        raise ValueError('Incomplete test data')
    out.mkdir(parents=True, exist_ok=False)
    raw = out / 'in_mfm.dll'
    raw.write_bytes(dll)
    archive = out / f'in_mfm-v{VERSION}-x86.zip'
    files = {'Plugins/in_mfm.dll': dll, 'in_mfm-README.md': (ROOT / 'README.md').read_bytes()}
    with ZipFile(archive, 'x') as z:
        for name, data in files.items():
            entry = ZipInfo(name)
            entry.create_system = 0
            entry.external_attr = 0x20
            z.writestr(entry, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(archive) as z:
        if set(z.namelist()) != files.keys() or any(z.read(k) != v for k, v in files.items()):
            raise ValueError('Package verification failed')
    with (out / 'SHA256SUMS.txt').open('x', encoding='ascii', newline='\n') as f:
        for file in [archive, raw]:
            digest = sha256(file.read_bytes()).hexdigest()
            print(digest, file.name)
            print(digest, file.name, sep='  ', file=f)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='New output directory')
    package(parser.parse_args().output)
