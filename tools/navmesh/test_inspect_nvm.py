import struct
import unittest
from inspect_nvm import FormatError, inspect


class InspectorTests(unittest.TestCase):
    def setUp(self):
        self.empty = b'JMXVNVM 1000' + struct.pack('<HIIII', 0, 0, 0, 0, 0)
        self.empty += bytes(0x12000 + 0x9304 + 0x24 + 0x90)

    def test_empty_region(self):
        result = inspect(self.empty)
        self.assertEqual(result['tail_offset'], 30)
        self.assertEqual(result['cells'], [])

    def test_truncated_sections(self):
        for length in (0, 11, 12, 13, 17, 29, 30, 100, len(self.empty) - 1):
            with self.subTest(length=length), self.assertRaises(FormatError):
                inspect(self.empty[:length])

    def test_bad_signature_and_extra_bytes(self):
        for data in (b'BAD!' + self.empty[4:], self.empty + b'x'):
            with self.assertRaises(FormatError):
                inspect(data)

    def test_unbounded_count(self):
        data = bytearray(self.empty)
        struct.pack_into('<I', data, 14, 0xffffffff)
        with self.assertRaises(FormatError):
            inspect(data)

    def test_missing_object_reference(self):
        data = b'JMXVNVM 1000' + struct.pack('<HII', 0, 1, 0)
        data += struct.pack('<ffffBH', 0, 0, 20, 20, 1, 0)
        with self.assertRaisesRegex(FormatError, 'missing object'):
            inspect(data)


if __name__ == '__main__':
    unittest.main()
