using System.Numerics;
namespace SroExtCert.Protocol;

internal sealed class PacketIntegrity
{
    private byte _previous, _left, _right;
    private readonly uint _polynomial;
    public PacketIntegrity(uint countSeed, byte checksumSeed)
    {
        uint state = countSeed == 0 ? 0x9ABFB3B6u : countSeed;
        uint Advance()
        {
            for (var bit = 0; bit < 32; bit++)
            {
                var feedback = (uint)(BitOperations.PopCount(state & 0xAFu) & 1);
                state = (BitOperations.RotateRight(state, 1) & 0xFFFFFFFEu) | feedback;
            }
            return state;
        }
        var first = Advance(); var second = Advance(); var third = Advance(); var fourth = Advance();
        _left = (byte)(third ^ fourth); if (_left == 0) _left = 1;
        _right = (byte)(first ^ second); if (_right == 0) _right = 1;
        _previous = (byte)(_left ^ _right);
        uint polynomial = checksumSeed;
        for (var bit = 0; bit < 8; bit++) polynomial = (polynomial >> 1) ^ ((polynomial & 1) != 0 ? 0xEDB88320u : 0);
        _polynomial = WirePolynomials.TryGetValue(checksumSeed, out var special) ? special : polynomial;
    }
    public byte NextCount()
    {
        var product = unchecked((byte)(_left * (~_previous + _right)));
        _previous = (byte)(product ^ (product >> 4));
        return _previous;
    }
    public byte Checksum(ReadOnlySpan<byte> bytes)
    {
        uint crc = uint.MaxValue;
        foreach (var item in bytes)
        {
            uint residue = (byte)(crc ^ item);
            for (var bit = 0; bit < 8; bit++) residue = (residue >> 1) ^ ((residue & 1) != 0 ? _polynomial : 0);
            crc = (crc >> 8) ^ residue;
        }
        return unchecked((byte)(crc + (crc >> 8) + (crc >> 16) + (crc >> 24)));
    }
    // Protocol data: the 38 Joymax deviations from the standard CRC-32 polynomial table.
    // These numeric values are interoperability facts, not an imported implementation/table.
    private static readonly IReadOnlyDictionary<byte, uint> WirePolynomials = new Dictionary<byte, uint>
    {
        [0] = 0x968BD6B1u,
        [18] = 0xF3B17148u,
        [19] = 0x8CBE41DEu,
        [55] = 0xB8B7A50Fu,
        [58] = 0xC6ECD9B2u,
        [73] = 0x0FA0F934u,
        [88] = 0x63B0D9C6u,
        [121] = 0x29D9C908u,
        [123] = 0xC757A8B4u,
        [125] = 0x3EB40D81u,
        [145] = 0x8708A2D2u,
        [175] = 0x46690E79u,
        [176] = 0xCB51B38Cu,
        [177] = 0xBC63831Au,
        [182] = 0x220214B9u,
        [184] = 0xC5B63BBEu,
        [192] = 0x9B6472B0u,
        [193] = 0xECE3F226u,
        [198] = 0x72076885u,
        [199] = 0x05000713u,
        [200] = 0x95BF4882u,
        [208] = 0x86D3D294u,
        [216] = 0x88085AE0u,
        [217] = 0xF10F6A70u,
        [240] = 0xBDBDF91Cu,
        [241] = 0xCABACD8Au,
        [242] = 0x53B39E30u,
        [243] = 0x24BCA3A6u,
        [244] = 0xBAD03B05u,
        [245] = 0xCDD706A3u,
        [246] = 0x54DE57E9u,
        [248] = 0xB366722Eu,
        [250] = 0x5D381B02u,
        [251] = 0x2B6F2B94u,
        [252] = 0xB4CBBE37u,
        [253] = 0xC3CC8EA1u,
        [254] = 0x5A0DDF1Bu,
        [255] = 0x2D02ED8Du
    };
}
