"""Prepara una carpeta para la SD a partir del ZIP de Actions y un APKM o XAPK local."""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, BadZipFile
from source.package_sd import FIXTURES, NRO, OUTPUT, ROOT, SD
from minimal import stage

LIMIT = 64 * 1024 * 1024


def read_member(z, name, limit=LIMIT):
    if z.namelist().count(name) != 1 or z.getinfo(name).file_size > limit:
        raise ValueError(f'Entrada incorrecta o duplicada en el ZIP — {name}')
    return z.read(name)


def diagnostic(artifact):
    with ZipFile(artifact) as outer:
        manifest = read_member(outer, 'SHA256SUMS', 1024).decode('ascii').splitlines()
        archive = read_member(outer, OUTPUT)
        nro = read_member(outer, NRO)
        expected = [f'{sha256(data).hexdigest()}  {name}' for name, data in
                    ((NRO, nro), (OUTPUT, archive))]
        if manifest != expected:
            raise ValueError('Los archivos del diagnóstico no coinciden con SHA256SUMS')
    if len(nro) < 128 or nro[16:20] != b'NRO0':
        raise ValueError('Cabecera del NRO incorrecta')
    files = {NRO: nro}
    with ZipFile(BytesIO(archive)) as inner:
        if sorted(inner.namelist()) != sorted((SD / leaf).as_posix() for leaf in (*FIXTURES, NRO)):
            raise ValueError('Contenido inesperado en el ZIP para SD')
        for leaf in (*FIXTURES, NRO):
            path = SD / leaf
            data = read_member(inner, path.as_posix())
            if data != (nro if leaf == NRO else (ROOT / path).read_bytes()):
                raise ValueError(f'El archivo {leaf} no corresponde con la compilación')
            files[leaf] = data
    return files


def assemble(artifact, package, output, dpi):
    if output.exists() or output.is_symlink():
        raise FileExistsError('Usa un destino nuevo para conservar los archivos existentes')
    files = diagnostic(artifact)
    output.parent.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory(dir=output.parent) as temp:
        folder = Path(temp) / 'sd'
        target = folder / SD
        target.mkdir(parents=True)
        for name, data in files.items():
            (target / name).write_bytes(data)
        stage(package, target / 'apple', dpi)
        folder.rename(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('artifact', type=Path)
    parser.add_argument('package', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--dpi', type=int, choices=(320, 480), default=320)
    args = parser.parse_args()
    try:
        assemble(args.artifact, args.package, args.output, args.dpi)
    except (ValueError, OSError, BadZipFile, RuntimeError) as exc:
        parser.exit(1, f'No se pudo preparar la SD — {exc}\n')
    print(f'Copia {args.output / "switch"} a la raíz de la SD. El arranque sigue en pruebas.')
