"""Offline v234 outdoor NVM inspector. Does not load or modify the game."""
import argparse
import json
import struct
from pathlib import Path


class FormatError(ValueError):
    pass


class Reader:
    def __init__(self, data):
        self.data = data
        self.offset = 0

    def take(self, size):
        if size < 0 or size > len(self.data) - self.offset:
            raise FormatError(f"truncated section at 0x{self.offset:x}: needs {size} bytes")
        start = self.offset
        self.offset += size
        return self.data[start:self.offset]

    def unpack(self, fmt):
        return struct.unpack('<' + fmt, self.take(struct.calcsize('<' + fmt)))


def inspect(data):
    r = Reader(data)
    if r.take(12) != b'JMXVNVM 1000':
        raise FormatError('unsupported NVM signature')
    objects = []
    for _ in range(r.unpack('H')[0]):
        start = r.offset
        raw = r.take(30)
        links = [r.unpack('HHH') for _ in range(r.unpack('H')[0])]
        objects.append(dict(offset=start, catalogue_id=struct.unpack_from('<I', raw)[0],
                            position=struct.unpack_from('<fff', raw, 4),
                            instance_id=struct.unpack_from('<H', raw, 22)[0],
                            region=struct.unpack_from('<H', raw, 28)[0],
                            raw_hex=raw.hex(), links=links))
    cell_count, cell_metadata = r.unpack('II')
    if cell_count > (len(data) - r.offset) // 17:
        raise FormatError('cell count exceeds remaining data')
    cells = []
    for _ in range(cell_count):
        bounds = r.unpack('ffff')
        refs = [r.unpack('H')[0] for _ in range(r.unpack('B')[0])]
        if any(index >= len(objects) for index in refs):
            raise FormatError('cell references missing object instance')
        cells.append(dict(bounds=bounds, object_indices=refs))
    edge_sections = {}
    for name, global_edge in [('global_edges', True), ('internal_edges', False)]:
        count = r.unpack('I')[0]
        size = 27 if global_edge else 23
        if count > (len(data) - r.offset) // size:
            raise FormatError(f'{name} count exceeds remaining data')
        edges = []
        for _ in range(count):
            geometry = r.unpack('ffff')
            flags, side_a, side_b = r.unpack('BBB')
            cell_a, cell_b = r.unpack('HH')
            item = dict(geometry=geometry, flags=flags, sides=[side_a, side_b],
                        cell_indices=[cell_a, cell_b])
            if global_edge:
                item['regions'] = r.unpack('HH')
            edges.append(item)
        edge_sections[name] = edges
    tail_offset = r.offset
    # CC69B0 reads these four blocks directly, without section counts.
    blocks = {}
    for name, size in [('tile_grid', 0x12000), ('height_grid', 0x9304),
                       ('opaque_24', 0x24), ('opaque_90', 0x90)]:
        blocks[name] = dict(offset=r.offset, size=size)
        r.take(size)
    if r.offset != len(data):
        raise FormatError(f'{len(data) - r.offset} unexplained trailing bytes')
    return dict(bytes=len(data), objects=objects, cells=cells,
                cell_metadata=cell_metadata, **edge_sections,
                tail_offset=tail_offset, blocks=blocks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path', type=Path, help='Outdoor .nvm file or directory')
    parser.add_argument('--json', type=Path, help='Write detailed data for one file')
    parser.add_argument('--report', type=Path, help='Write directory validation summary')
    args = parser.parse_args()
    if args.json and args.path.is_dir():
        parser.error('--json requires a single file')
    paths = sorted(args.path.glob('*.nvm')) if args.path.is_dir() else [args.path]
    failures = []
    totals = dict(files=0, objects=0, cells=0, global_edges=0, internal_edges=0)
    for path in paths:
        try:
            result = inspect(path.read_bytes())
            totals['files'] += 1
            for key in ('objects', 'cells', 'global_edges', 'internal_edges'):
                totals[key] += len(result[key])
            if args.json:
                args.json.write_text(json.dumps(result, indent=2), encoding='utf-8')
        except (OSError, FormatError) as exc:
            failures.append(dict(file=str(path), error=str(exc)))
    report = dict(totals=totals, failures=failures)
    if args.report:
        args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(dict(totals=totals, unsupported_or_incomplete=len(failures)), indent=2))
    return 1 if failures or not paths else 0


if __name__ == '__main__':
    raise SystemExit(main())
