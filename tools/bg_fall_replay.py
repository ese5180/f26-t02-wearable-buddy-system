#!/usr/bin/env python3
"""Replay a USB fall dump or CSV through the actual firmware C detector."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FIELDS = 'pre_ms post_ms impact_mg low_mg cue_ms rotation_dps settling_ms still_ms still_band_mg still_dps cooldown_ms'.split()

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--cc', default='cc')
    args = p.parse_args()
    text = re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', args.capture.read_text())
    config = re.search(r'# config ([^\r\n]+)', text)
    values = dict(re.findall(r'(\w+)=(\d+)', config[1])) if config else {}
    if config and any(k not in values for k in FIELDS):
        p.error('incomplete configuration metadata')
    rows = re.findall(r'(?m)^\s*(\d+(?:,-?\d+){6})\s*$', text)
    if not rows:
        p.error('no complete sample rows')
    count = re.search(r'# capture samples=(\d+)', text)
    if count and (len(rows) != int(count[1]) or '# end capture' not in text):
        p.error('truncated or interleaved capture; capture again before replaying')
    with tempfile.TemporaryDirectory(prefix='bg-fall-replay-') as tmp:
        binary = Path(tmp) / 'replay'
        subprocess.run([args.cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'firmware/include'),
                        str(ROOT / 'firmware/src/sensors/fall_detection.c'),
                        str(ROOT / 'tests/fall_detection/replay.c'), '-o', str(binary)], check=True)
        command = [str(binary)] + ([values[k] for k in FIELDS] if config else [])
        if config and 'require_cue' in values:  # 1.6.24+: test-profile dumps
            command.append(values['require_cue'])
        subprocess.run(command, input='\n'.join(rows)+'\n', text=True, check=True)

if __name__ == '__main__':
    main()
