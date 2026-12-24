# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read the TB322FC SKU2 AudioReach device graph. Emit only to a build directory."""
import argparse
import hashlib
from pathlib import Path
import struct

ACDB = Path(__file__).resolve().parents[3] / 'stock.acdb'
DIGEST = '9d4b5fd0f21bb2fe1fd91fddeb97fe5f5acd3a9ccd0b8251c01103d47a879c47'


def check(value, message):
    if not value:
        raise ValueError(message)


def words(*values):
    return struct.pack('<%dI' % len(values), *values)


def graph(blob):
    check(blob[:4] == b'ACDB' and hashlib.sha256(blob).hexdigest() == DIGEST,
          'unexpected SKU2 database')
    # Locate the APM graph by subgraph property header, not a raw occurrence
    # of the module ID (the tag index contains two more occurrences).
    sg = 0xb0000093
    marker = words(1, 0x08001001, 76, 1, sg, 5)
    found, pos = [], 0
    while True:
        pos = blob.find(marker, pos)
        if pos < 0:
            break
        parts = []
        for tag in (1, 0, 2, 3, 4):
            iid, param, size = struct.unpack_from('<III', blob, pos)
            check(iid == 1 and param == 0x08001000 + tag and size % 4 == 0 and
                  0 < size < 512, 'APM block header')
            pos += 12
            padded = (size + 7) & ~7
            body = blob[pos:pos+padded]
            check(len(body) == padded and not any(body[size:]), 'APM padding')
            parts.append((param, body))
            pos += padded
        check(parts[2][1] == words(1, sg, 0xe00000c2, 4, 0x07001010, 0x434a,
                                  0x0700101a, 0x434b, 0x07001011, 0x434c,
                                  0x07001069, 0x434d), 'DP module list')
        check(parts[4][1] == words(3, 0x434a, 1, 0x434c, 2, 0x434c, 1, 0x434b, 2,
                                   0x434b, 1, 0x434d, 2, 0), 'DP connections')
        # In-band GPR uses a fourth header word for per-parameter status.
        found.append(b''.join(words(1, tag, len(data), 0) + data for tag, data in parts))
    check(len(found) == 11 and len(set(found)) == 1, 'inconsistent DP graph variants')
    check(len(found[0]) == 472, 'graph exceeds one 512-byte intent')
    return found[0]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--acdb', type=Path, default=ACDB)
    parser.add_argument('--out', type=Path, help='temporary DSP header')
    args = parser.parse_args()
    data = graph(args.acdb.read_bytes())
    if args.out:
        with args.out.open('x', encoding='ascii') as out:
            for row in range(0, len(data), 16):
                out.write('    ' + ', '.join('0x%02x' % v for v in data[row:row+16]) + ',\n')
    print('SKU2 DP sink 0x07001069, 11 matching graphs, 472-byte payload, SHA256',
          hashlib.sha256(data).hexdigest())
