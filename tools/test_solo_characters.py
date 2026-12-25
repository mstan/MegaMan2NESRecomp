#!/usr/bin/env python3
"""Select must rotate only inside the chosen solo set, from every start.

  py -3 tools/test_solo_characters.py EXE ROM OUTDIR

Runs tests/routes/solo_characters.route headless for each set and starting
character and reads the character standing after each Select press.
Exit 0: all as expected.
"""
import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import qa_route  # noqa: E402

NAMES = ['megaman', 'protoman', 'bass']
SETS = {'megaman-protoman': [0, 1], 'megaman-bass': [0, 2], 'protoman-bass': [1, 2], 'all': [0, 1, 2]}
CHECKS = (1570, 1630, 1690, 1749)   # before the first press, then after each


def main():
    exe, rom, out = (Path(a).resolve() for a in sys.argv[1:4])
    out.mkdir(parents=True, exist_ok=True)
    last, lines = qa_route.expand(qa_route.ROOT / 'tests/routes/solo_characters.route')
    (out / 'input.txt').write_text('\n'.join(lines) + '\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy')
    bad = 0
    # None: the defaults of a player who never opened the settings
    cases = [(None, None)] + [(s, c) for s in SETS for c in range(3)]
    for name, start in cases:
        chars = SETS[name or 'megaman-protoman']
        begin = 1 if start is None else start
        first = begin if begin in chars else chars[0]
        want = [chars[(chars.index(first) + n) % len(chars)] for n in range(4)]
        log = out / f'{name}_{start}.jsonl'
        args = [] if name is None else ['--proto-characters', name, '--proto-start', NAMES[start]]
        cmd = [str(exe), str(rom), '--headless', '--frames', str(last + 1), '--input', str(out / 'input.txt'),
               '--no-save', '--protoman', 'on', '--mm2bp-log', str(log)] + args
        log.unlink(missing_ok=True)
        with open(out / 'run.log', 'w') as f:
            rc = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env).returncode
        got = None
        if rc == 0:
            rows = [json.loads(line)['proto'] for line in open(log)]
            got = [rows[f]['selected'] if not rows[f]['teleport'] else 'teleporting' for f in CHECKS]
        ok = got == want
        bad += not ok
        print('ok  ' if ok else 'FAIL', name or 'default', NAMES[start] if start is not None else 'default',
              'rc', rc, 'want', want, 'got', got)
    print('FAILED' if bad else 'PASSED', len(cases) - bad, 'of', len(cases))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
