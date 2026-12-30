"""Preparación local de Lunaria. No instala ni inicia Android."""
import argparse
import json
from pathlib import Path
import struct
import tempfile
from zipfile import ZipFile
from lunaria import prepare, select, ARM, BASE, PROFILE

ROOT = 'libandroidappmusic.so'


def needed(data):
    if data[:6] != b'\x7fELF\x02\x01' or struct.unpack_from('<H', data, 18)[0] != 183:
        raise ValueError('Se esperaba ELF64 ARM64')
    offset = struct.unpack_from('<Q', data, 40)[0]
    stride, count = struct.unpack_from('<HH', data, 58)
    sections = [struct.unpack_from('<IIQQQQIIQQ', data, offset + i*stride) for i in range(count)]
    dynamic = next(s for s in sections if s[1] == 6)
    table = sections[dynamic[6]]
    strings = data[table[4]:table[4]+table[5]]
    result = []
    for pos in range(dynamic[4], dynamic[4]+dynamic[5], dynamic[9]):
        tag, val = struct.unpack_from('<qQ', data, pos)
        if tag == 0:
            break
        if tag == 1:
            result.append(strings[val:strings.index(0, val)].decode('ascii'))
    return result


def dex_types(data):
    if not data.startswith(b'dex\n'):
        raise ValueError('DEX inválido')
    _, strings, count, types = struct.unpack_from('<IIII', data, 56)
    for i in range(count):
        index = struct.unpack_from('<I', data, types+4*i)[0]
        offset = struct.unpack_from('<I', data, strings+4*index)[0]
        while data[offset] & 128:
            offset += 1
        raw = data[offset+1:data.index(0, offset+1)].lstrip(b'[')
        if raw.startswith(b'Landroid/'):
            yield raw[1:-1].decode('ascii', 'replace').replace('/', '.')


def closure(graph, root):
    seen, external, queue = set(), set(), [root]
    while queue:
        item = queue.pop()
        if item not in graph:
            external.add(item)
        elif item not in seen:
            seen.add(item)
            queue.extend(graph[item])
    return sorted(seen), sorted(external)


def scan(folder, dpi, profile=PROFILE):
    files = select(dpi)
    with ZipFile(folder / ARM) as arm:
        graph = {Path(n).name: needed(arm.read(n)) for n in arm.namelist()
                 if n.startswith('lib/arm64-v8a/') and n.endswith('.so')}
    bundled, external = closure(graph, ROOT)
    with ZipFile(folder / BASE) as base:
        dex = [n for n in base.namelist() if n.startswith('classes') and n.endswith('.dex')]
        refs = set()
        for name in dex:
            refs.update(dex_types(base.read(name)))
    return dict(schema=1, launchable=False, dpi=dpi,
                files=[dict(name=n, sha256=profile[n], bytes=(folder/n).stat().st_size) for n in files],
                apk_bytes=sum((folder/n).stat().st_size for n in files),
                dex=dex, android_type_count=len(refs),
                example_types=sorted(refs.intersection({
                    'android.app.Activity', 'android.app.Application', 'android.media.AudioTrack',
                    'android.media.MediaCodec', 'android.os.Binder', 'android.view.Surface',
                    'android.webkit.WebView', 'android.content.pm.PackageManager'})),
                root=ROOT, linked_from_root=bundled, external_from_root=external,
                other_libraries=sorted(set(graph)-set(bundled)),
                external_all=sorted({x for deps in graph.values() for x in deps}-set(graph)),
                needed=graph)


def stage(source, destination, dpi=320):
    if destination.exists():
        raise FileExistsError('Usa un destino nuevo. No se sobrescriben datos.')
    destination.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        folder = Path(temp)
        profile = prepare(source, folder)
        report = scan(folder, dpi, profile)
        output = folder / 'app'
        output.mkdir()
        for record in report['files']:
            (folder / record['name']).rename(output / record['name'])
        (output / 'profile.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
        output.rename(destination)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('xapk', type=Path)
    p.add_argument('destino', type=Path)
    p.add_argument('--dpi', type=int, default=320)
    args = p.parse_args()
    result = stage(args.xapk, args.destino, args.dpi)
    print('Preparado sin Android. Solo datos de aplicación, sin motor ejecutable.')
    print(result['apk_bytes'], 'bytes de APK. Informe:', args.destino / 'profile.json')
