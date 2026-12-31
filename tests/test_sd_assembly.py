import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile
from io import BytesIO
from hashlib import sha256
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from preparar_sd import diagnostic, assemble, SD, ROOT, NRO, OUTPUT, FIXTURES


def fixture(artifact, extra=False, corrupt=False):
    data = bytes(16) + b'NRO0' + bytes(108)
    inner = BytesIO()
    with ZipFile(inner, 'w') as archive:
        archive.writestr((SD / NRO).as_posix(), data)
        for name in FIXTURES:
            archive.write(ROOT / SD / name, (SD / name).as_posix())
        if extra:
            archive.writestr('unexpected', b'x')
    with ZipFile(artifact, 'w') as outer:
        outer.writestr(NRO, data)
        outer.writestr(OUTPUT, inner.getvalue())
        outer.writestr('SHA256SUMS', 'bad' if corrupt else
                       f'{sha256(data).hexdigest()}  {NRO}\n{sha256(inner.getvalue()).hexdigest()}  {OUTPUT}\n')


with TemporaryDirectory() as work:
    artifact = Path(work) / 'test.zip'
    output = Path(work) / 'stage'
    for flags in ({'extra': True}, {'corrupt': True}):
        fixture(artifact, **flags)
        try:
            diagnostic(artifact)
        except ValueError:
            continue
        raise AssertionError('Unexpected archive accepted')
    fixture(artifact)
    with patch('preparar_sd.stage', side_effect=ValueError):
        try:
            assemble(artifact, None, output, 320)
        except ValueError:
            pass
    assert not output.exists()
    with patch('preparar_sd.stage') as stage:
        assemble(artifact, None, output, 480)
        assert stage.call_args.args[2] == 480
        assert {p.name for p in (output / SD).iterdir()} == set(FIXTURES) | {NRO}
        try:
            assemble(artifact, None, output, 320)
        except FileExistsError:
            pass
        else:
            raise AssertionError('Destination reused')
print('PASS SD assembly, archive membership, hashes, rollback and existing destination')
