"""Run from VS x64 developer shell: python TarBenchmark.py OLD_DIST NEW_DIST --full --runs 3"""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
import hashlib
import io
import json
from pathlib import Path
import random
import statistics
import subprocess
import tarfile
import tempfile
import time
import zipfile

K = ct.WinDLL('kernel32', use_last_error=True)
P = ct.WinDLL('psapi', use_last_error=True)


class Memory(ct.Structure):
    _fields_ = [('cb', wt.DWORD), ('faults', wt.DWORD)] + [
        (k, ct.c_size_t) for k in 'peak working pp p pn n page peakpage'.split()]


def run_gui(exe, arc, out):
    start = time.perf_counter()
    with subprocess.Popen([exe, 'x', '-spe', '-y', '-aoa', '-o' + str(out), '--', arc]) as proc:
        try:
            rc = proc.wait(timeout=600)
        except subprocess.TimeoutExpired:
            proc.kill()
            raise
        elapsed = (time.perf_counter() - start) * 1000
        if rc:
            raise RuntimeError((arc, rc))
        mem = Memory()
        mem.cb = ct.sizeof(mem)
        counters = (ct.c_ulonglong * 6)()
        handle = wt.HANDLE(int(proc._handle))
        if not (P.GetProcessMemoryInfo(handle, ct.byref(mem), mem.cb) and
                K.GetProcessIoCounters(handle, ct.byref(counters))):
            raise ct.WinError(ct.get_last_error())
        return elapsed, mem.peak / 1048576, counters[4]


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1048576), b''):
            h.update(block)
    return h.digest()


def fixture(arc, count, size, depth, zeros=False, mixed=False):
    expected = {}
    rng = random.Random(15)
    block = bytes(min(size, 1048576)) if zeros else rng.randbytes(min(size, 1048576))
    with tarfile.open(arc, 'w:gz', compresslevel=1) as tar:
        for i in range(count):
            name = 'd/' * depth + str(i // 500) + '/' + str(i)
            info = tarfile.TarInfo('project/' + name)
            info.size = size
            h = hashlib.sha256()

            class Content:
                def read(self, n):
                    data = block[:n]
                    h.update(data)
                    return data
            tar.addfile(info, Content())
            expected[info.name if mixed else name] = h.digest()
        if mixed:
            tar.addfile(tarfile.TarInfo('other'))
            expected['other'] = hashlib.sha256(b'').digest()
    return expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dist', type=Path, nargs='+')
    parser.add_argument('--runs', type=int, default=3)
    parser.add_argument('--full', action='store_true')
    parser.add_argument('--report', type=Path)
    parser.add_argument('--max-regression', type=float, help='fail when median elapsed time increases by this percent')
    args = parser.parse_args()
    if args.runs < 1:
        parser.error('runs must be positive')
    report = {}
    failures = []

    def record(name, key, values):
        result = {k: round(statistics.median(col), 4) for k, col in zip(key, zip(*values))}
        rows = report.setdefault(name, [])
        if rows and args.max_regression is not None:
            if result['ms'] > rows[0]['ms'] * (1 + args.max_regression / 100):
                failures.append(name)
        rows.append(result)
        print(name, len(rows), result, flush=True)
        if args.report:
            args.report.write_text(json.dumps(dict(dist=list(map(str, args.dist)), runs=args.runs,
                                                   results=report), indent=2), encoding='utf8')

    with tempfile.TemporaryDirectory(prefix='7zbench-') as temp:
        root = Path(temp)
        test = root / 'MenuContract.exe'
        subprocess.run(['cl', '/nologo', '/std:c++17', '/EHsc', '/utf-8', '/DUNICODE', '/D_UNICODE',
                        '/Fe:' + str(test), Path(__file__).resolve().with_name('MenuContract.cpp'),
                        'ole32.lib', 'shell32.lib', 'user32.lib', 'gdi32.lib', 'uuid.lib', 'advapi32.lib'],
                       cwd=root, check=True)
        selected = root / 'selection'
        selected.mkdir()
        for i in range(1000):
            (selected / (str(i) + '.zip')).touch()
        bins = []
        for i, dist in enumerate(args.dist):
            folder = root / str(i)
            bins.append(folder)
            with zipfile.ZipFile(dist / '7-Zip-Menu-x64.msix') as z:
                for n in ['7zG.exe', '7z.dll', '7-zip.dll']:
                    z.extract(n, folder)
            lines = subprocess.check_output([test, '--bench', folder / '7-zip.dll', selected]).splitlines()
            for count in (1, 100, 1000):
                rows = [list(map(float, line.split()[2:])) for line in lines
                        if line.startswith(('BENCH %d ' % count).encode())]
                if len(rows) != 7:
                    raise RuntimeError('missing menu measurements')
                record('menu-' + str(count), ['ms', 'fast', 'slow', 'enum'], [[sum(r)] + r for r in rows])
        mb = 1 << 20
        cases = dict(small=(1000, 64, 4), single=(1, 24*mb, 1), large=(1, 100*mb, 1),
                     late=(1, 12*mb, 1, False, True), deep=(1, 128, 80))
        if args.full:
            cases.update(medium=(10000, 128, 3), many=(50000, 32, 5), empty=(20000, 0, 3),
                         huge=(1, 500*mb, 1), gib=(1, 1024*mb, 1), zeros=(1, 1024*mb, 1, True))
        for name, params in cases.items():
            arc = root / 'project.tar.gz'
            expected = fixture(arc, *params)
            samples = [[] for _ in bins]
            for run in range(args.runs + 1):
                for i in (reversed(range(len(bins))) if run % 2 else range(len(bins))):
                    with tempfile.TemporaryDirectory(dir=root) as dest:
                        out = Path(dest) / 'project'
                        values = run_gui(bins[i] / '7zG.exe', arc, out)
                        if run:
                            samples[i].append(values)
                        actual = {f.relative_to(out).as_posix(): digest(f) for f in out.rglob('*') if f.is_file()}
                        if actual != expected:
                            raise RuntimeError((name, i, run, 'output mismatch'))
            for sample in samples:
                record(name, ['ms', 'peakMiB', 'writeBytes'], sample)
    if failures:
        raise SystemExit('regressions: ' + ', '.join(failures))


if __name__ == '__main__':
    main()

