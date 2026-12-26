"""Offline catalogue for navigation research; never loaded by ext_client."""
import argparse
import hashlib
import json
from collections import Counter, defaultdict
from pathlib import Path


def read_rows(root, name, sources):
    data = (root / name).read_bytes()
    encoding = 'utf-16' if data.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig'
    text = data.decode(encoding)
    rows = []
    for line, value in enumerate(text.splitlines(), 1):
        if value.strip() and not value.lstrip().startswith(('#', '//')):
            rows.append((line, value.split('\t')))
    sources[name] = {'sha256': hashlib.sha256(data).hexdigest(), 'rows': len(rows),
                     'encoding': encoding, 'column_counts': dict(Counter(len(r) for _, r in rows))}
    return rows


def position(region, values):
    region = int(region) & 0xffff
    xyz = [float(v) for v in values]
    return {'region': f'{region:04X}', 'local_xyz': xyz,
            'outdoor': region < 0x8000,
            'outdoor_xz': [(region & 255) * 1920 + xyz[0], (region >> 8) * 1920 + xyz[2]]
            if region < 0x8000 else None}


def export(root):
    sources, warnings, gates, links = {}, [], {}, []
    for line, r in read_rows(root, 'teleportdata.txt', sources):
        if len(r) != 13:
            raise ValueError(f'teleportdata.txt:{line}: expected 13 columns, got {len(r)}')
        if int(r[0]) != 1:
            continue
        gate = int(r[1])
        if gate in gates:
            warnings.append(f'duplicate gate {gate}, line {line}; last row retained')
        gates[gate] = {'line': line, 'id': gate, 'code': r[2], 'npc_ref': int(r[3]),
                       'name_key': r[4], 'landing': position(r[5], r[6:9]),
                       'range_raw': int(r[9]), 'tail_raw': r[10:]}
    spawns = defaultdict(list)
    relevant_refs = {g['npc_ref'] for g in gates.values()}
    for line, r in read_rows(root, 'npcpos.txt', sources):
        if len(r) != 5:
            raise ValueError(f'npcpos.txt:{line}: expected 5 columns, got {len(r)}')
        ref = int(r[0])
        if ref in relevant_refs:
            spawns[ref].append({'line': line, **position(r[1], r[2:5])})
    for g in gates.values():
        g['npc_spawns'] = spawns[g['npc_ref']]
    for line, r in read_rows(root, 'teleportlink.txt', sources):
        if len(r) < 22:
            raise ValueError(f'teleportlink.txt:{line}: expected at least 22 columns, got {len(r)}')
        if any(r[22:]):
            warnings.append(f'teleportlink.txt:{line}: extra fields after native category column: {r[22:]}')
        if int(r[0]) != 1:
            continue
        src, dst = int(r[1]), int(r[2])
        if src not in gates or dst not in gates:
            warnings.append(f'link at line {line} references absent active gate {src}->{dst}')
        links.append({'line': line, 'source': src, 'destination': dst, 'base_fee': int(r[3]),
                      'flags_raw': [int(v) for v in r[4:6]],
                      'conditions_raw': [[int(v) for v in r[i:i+3]] for i in range(6, 21, 3)],
                      'category_raw': int(r[21]), 'extra_columns_raw': r[22:]})
    routes = defaultdict(lambda: {'points': 0, 'regions': set()})
    for line, r in read_rows(root, 'pathpointdata.txt', sources):
        if len(r) < 8:
            raise ValueError(f'pathpointdata.txt:{line}: fewer than 8 columns')
        if int(r[0]) != 1:
            continue
        routes[r[1]]['points'] += 1
        routes[r[1]]['regions'].add(f'{int(r[4]) & 0xffff:04X}')
    raw_tables = {}
    for name in ('wlocalmap.txt', 'dungeonmap.txt', 'worldmap_instanceinfo.txt',
                 'worldmap_localinfo.txt', 'refoptionalteleport.txt', 'npcinteraction.txt'):
        rows = read_rows(root, name, sources)
        # Keep undecoded fields explicit rather than inventing schema names.
        if name != 'worldmap_localinfo.txt':
            raw_tables[name] = [{'line': n, 'columns': r} for n, r in rows]
    pair_counts = Counter((e['source'], e['destination']) for e in links)
    return {'schema_version': 1, 'warning': 'Static catalogue only. Link presence does not establish '
            'server eligibility, final price, live NPC availability or walkable connectivity.',
            'sources': sources, 'summary': {'active_gates': len(gates), 'active_links': len(links),
            'outdoor_gates': sum(g['landing']['outdoor'] for g in gates.values()),
            'gate_npc_refs_with_spawns': sum(bool(v) for v in spawns.values()), 'authored_routes': len(routes),
            'duplicate_directed_pairs': sum(n > 1 for n in pair_counts.values())},
            'gates': sorted(gates.values(), key=lambda g: g['id']), 'links': links,
            'authored_routes': {k: {'points': v['points'], 'regions': sorted(v['regions'])}
                                for k, v in sorted(routes.items())},
            'raw_tables': raw_tables, 'warnings': warnings}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('textdata', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = export(args.textdata)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result['summary'], indent=2))
    print(f"Warnings: {len(result['warnings'])}; output: {args.output}")


if __name__ == '__main__':
    main()
