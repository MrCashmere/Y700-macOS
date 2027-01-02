# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Check the sealed, already-run results; this is NOT a replay of the test suite."""
from hashlib import sha256
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
GOLD = '5d41ed078d65d807b0a0aae00d57d50fb126b49d095de5dfed77a104e7a12413'

def require(test, message):
    if not test:
        raise SystemExit('evidence mismatch: ' + message)

def strict_object(pairs):
    values = dict(pairs)
    require(len(values) == len(pairs), 'duplicate evidence key')
    return values

def load(data):
    return json.loads(data, object_pairs_hook=strict_object,
                      parse_constant=lambda value: require(False, 'unexpected ' + value))

def json_equal(left, right):
    # JSON has one number kind: 4 equals 4.0, but false is NOT zero.
    if type(left) in (float, int) and type(right) in (float, int):
        return all(type(x) is int or math.isfinite(x) for x in (left, right)) and left == right
    if type(left) is not type(right):
        return False
    if isinstance(left, dict):
        return left.keys() == right.keys() and all(json_equal(left[k], right[k]) for k in left)
    if isinstance(left, list):
        return len(left) == len(right) and all(json_equal(a, b) for a, b in zip(left, right))
    return left == right

def verify():
    # SHA256SUMS covers the sealed tracked files except itself, not unrelated local output.
    names = set()
    for line in (HERE / 'SHA256SUMS').read_text().splitlines():
        expected, name = line.split('  ', 1)
        p = (HERE / name).resolve()
        require(p.is_relative_to(HERE) and not (HERE / name).is_symlink(), name)
        require(name not in names and p.is_file(), name)
        require(sha256(p.read_bytes()).hexdigest() == expected, name)
        names.add(name)
    require({'rounds.jsonl', 'ci/verification.json', 'stage.json', 'verify.py'} <= names,
            'required evidence not covered')
    data = (HERE / 'rounds.jsonl').read_bytes()
    rows = [load(x) for x in data.splitlines()]
    receipt = load((HERE / 'ci/verification.json').read_bytes())
    require(GOLD == receipt['rounds_sha256'] == sha256(data).hexdigest(), 'master index')
    require(receipt['count'] == len(rows) == 2000 and len({r['name'] for r in rows}) == 2000,
            'row count or duplicate names')
    for i, row in enumerate(rows, 1511):
        require(row['round'] == i and row['status'] == 'PASS', str(i))
        require(json_equal(row['expected'], row['actual']), str(i))
    require(receipt['stage_receipt_sha256'] == sha256((HERE / 'stage.json').read_bytes()).hexdigest(), 'stage')
    require([(receipt['lanes'][k]['start'], receipt['lanes'][k]['end']) for k in ('gpu','display','peripherals','systems')]
            == [(a,a+499) for a in (1511,2011,2511,3011)], 'lane ranges')
    print('Verified sealed files and 2000 unique records R1511-R3510. No tests or hardware were run by this checker.')

if __name__ == '__main__':
    verify()
