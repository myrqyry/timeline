#!/usr/bin/env python3
"""Promote only successful, complete native captures; no private logs are published."""
import argparse, hashlib, json, re, struct
from pathlib import Path
from datetime import date

ROOT = Path(__file__).resolve().parents[1]
SHOTS = ('timeline', 'macro-strip', 'timeline-compact', 'record', 'add-event',
         'rules', 'inspector', 'morph', 'recorded-take')
def promote(dark, stock):
    dest = ROOT / 'site/screenshots'
    entries = [(dark, 'studio', 'studio'), (stock, 'studio', 'studio-standard')]
    entries += [(stock, x, x) for x in SHOTS]
    files, rows = {}, []
    for run, source, target in entries:
        assert (run/'receipt.txt').read_text().strip() == 'PASS', f'Capture failed: {run}'
        proof = (run/'provenance.txt').read_text().splitlines()
        assert proof[-1] == 'OBS_EXIT=0'
        assert all(re.fullmatch(r'[0-9a-f]{64}', proof[i].split(': ',1)[1]) for i in (2,3))
        assert re.fullmatch(r'[0-9a-f]{40}', proof[0].split(': ',1)[1])
        assert proof[4].startswith('OBS Studio - ')
        assert hashlib.sha256((ROOT/'tests/native/showcase-probe.cpp').read_bytes()).hexdigest() == proof[3].split(': ',1)[1]
        log = (run/'obs.log').read_text()
        assert 'TIMELINE_SHOWCASE recorded-cue-added=1' in log
        assert 'TIMELINE_SHOWCASE capture-count=1' in log
        assert not re.search(r'TIMELINE_SHOWCASE .*=[0]$',log,re.M)
        name = target+'.png'
        bytes_ = (run/(source+'.png')).read_bytes()
        assert bytes_.startswith(b'\x89PNG\r\n\x1a\n')
        w,h = struct.unpack('>II',bytes_[16:24])
        assert w>=100 and h>=35
        files[name] = bytes_
        rows.append(dict(file=name,sha256=hashlib.sha256(bytes_).hexdigest(),width=w,height=h,
            source_revision=proof[0].split(': ',1)[1],theme=proof[1].split(': ',1)[1],
            module_sha256=proof[2].split(': ',1)[1],probe_sha256=proof[3].split(': ',1)[1],
            obs_version=proof[4],capture_mode='native_obs_capture',receipt='PASS',
            capture_date=date.today().isoformat()))
    assert len({r['source_revision'] for r in rows}) == 1
    assert len({r['module_sha256'] for r in rows}) == 1
    assert len({r['sha256'] for r in rows}) == len(rows), 'Duplicate capture'
    dest.mkdir(parents=True,exist_ok=True)
    for name, bytes_ in files.items():
        (dest/name).write_bytes(bytes_)
    (dest/'manifest.json').write_text(json.dumps(sorted(rows,key=lambda r:r['file']),indent=2)+'\n')
    print(f'Promoted {len(rows)} validated native screenshots')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('dark',type=Path);p.add_argument('stock',type=Path)
    a=p.parse_args();promote(a.dark,a.stock)
