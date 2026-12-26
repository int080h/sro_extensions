using Org.BouncyCastle.Crypto.Engines;
using Org.BouncyCastle.Crypto.Parameters;
namespace SroExtCert.Protocol;

// Joymax stores each Blowfish word little-endian; the library uses standard big-endian blocks.
internal sealed class BlockCipher
{
    private readonly BlowfishEngine _encrypt = new();
    private readonly BlowfishEngine _decrypt = new();
    public BlockCipher(ReadOnlySpan<byte> key)
    {
        var parameter = new KeyParameter(key.ToArray());
        _encrypt.Init(true, parameter);
        _decrypt.Init(false, parameter);
    }
    public byte[] Apply(ReadOnlySpan<byte> input, bool encrypt)
    {
        if (!encrypt && input.Length % 8 != 0) throw new InvalidDataException("Invalid cipher block size.");
        var result = new byte[(input.Length + 7) & ~7];
        input.CopyTo(result);
        Span<byte> block = stackalloc byte[8];
        for (var offset = 0; offset < result.Length; offset += 8)
        {
            for (var i = 0; i < 8; i++) block[i] = result[offset + (i ^ 3)];
            (encrypt ? _encrypt : _decrypt).ProcessBlock(block, block);
            for (var i = 0; i < 8; i++) result[offset + (i ^ 3)] = block[i];
        }
        return result;
    }
}
