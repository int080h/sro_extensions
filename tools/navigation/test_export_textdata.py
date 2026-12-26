"""Regression checks for research-data joins and native column interpretation."""
import tempfile
import unittest
from pathlib import Path

from export_textdata import export


class CatalogueChecks(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        for name in ('teleportdata.txt', 'teleportlink.txt', 'npcpos.txt', 'pathpointdata.txt',
                     'wlocalmap.txt', 'dungeonmap.txt', 'worldmap_instanceinfo.txt',
                     'worldmap_localinfo.txt', 'refoptionalteleport.txt', 'npcinteraction.txt'):
            self.write(name, '')
        self.write('teleportdata.txt',
                   '1\t42\tGATE_A\t2031\tSN_A\t25000\t976\t-6\t1834\t60\t1\t0\t1\n'
                   '1\t43\tGATE_B\t2034\tSN_B\t-32767\t10\t20\t30\t60\t0\t0\t1\n')
        self.link = [1, 42, 43, 500, 0, 0, 1, 20, 999, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1]
        self.write('teleportlink.txt', '\t'.join(map(str, self.link)))

    def write(self, name, value):
        (self.root / name).write_text(value, encoding='utf-16')

    def test_spawn_is_not_landing_and_multiple_positions_survive(self):
        self.write('npcpos.txt', '2031\t25000\t1009.54\t0\t1902.64\n'
                   '2031\t25255\t334.99\t0\t34.18\n')
        data = export(self.root)
        gate = data['gates'][0]
        self.assertEqual(gate['landing']['local_xyz'], [976, -6, 1834])
        self.assertEqual(gate['npc_spawns'][0]['local_xyz'], [1009.54, 0, 1902.64])
        self.assertEqual(len(gate['npc_spawns']), 2)
        self.assertEqual(data['summary']['gate_npc_refs_with_spawns'], 1)
        self.assertEqual(gate['landing']['outdoor_xz'], [323536, 188074])

    def test_dungeon_coordinates_are_not_projected_as_outdoor(self):
        gate = export(self.root)['gates'][1]
        self.assertEqual(gate['landing']['region'], '8001')
        self.assertFalse(gate['landing']['outdoor'])
        self.assertIsNone(gate['landing']['outdoor_xz'])

    def test_directed_link_and_condition_triples(self):
        data = export(self.root)
        self.assertEqual(len(data['links']), 1)
        self.assertEqual((data['links'][0]['source'], data['links'][0]['destination']), (42, 43))
        self.assertEqual(data['links'][0]['conditions_raw'][:2], [[1, 20, 999], [2, 0, 0]])

    def test_extra_column_does_not_shift_native_category(self):
        self.link[21] = 0
        self.write('teleportlink.txt', '\t'.join(map(str, self.link + [100])))
        data = export(self.root)
        self.assertEqual(data['links'][0]['category_raw'], 0)
        self.assertEqual(data['links'][0]['extra_columns_raw'], ['100'])
        self.assertEqual(len(data['warnings']), 1)

    def test_absent_gate_is_reported_without_inventing_destination(self):
        self.link[2] = 999
        self.write('teleportlink.txt', '\t'.join(map(str, self.link)))
        data = export(self.root)
        self.assertEqual(len(data['gates']), 2)
        self.assertIn('42->999', data['warnings'][0])

    def test_truncated_link_fails_with_source_line(self):
        self.write('teleportlink.txt', '1\t42\t43')
        with self.assertRaisesRegex(ValueError, 'teleportlink.txt:1:'):
            export(self.root)


if __name__ == '__main__':
    unittest.main()
