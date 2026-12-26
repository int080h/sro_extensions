using System.Buffers.Binary;
using System.Text;
namespace SroExtCert.Protocol;

internal sealed record WireMessage(ushort Opcode, byte[] Payload, bool Encrypted = false, bool Massive = false)
{
    public PayloadReader Open() => new(Payload);
}
internal sealed class PayloadWriter
{
    private readonly MemoryStream _stream = new();
    public PayloadWriter U8(byte value) { _stream.WriteByte(value); return this; }
    public PayloadWriter U16(ushort value) { Span<byte> b = stackalloc byte[2]; BinaryPrimitives.WriteUInt16LittleEndian(b, value); return Bytes(b); }
    public PayloadWriter I16(short value) => U16(unchecked((ushort)value));
    public PayloadWriter U32(uint value) { Span<byte> b = stackalloc byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(b, value); return Bytes(b); }
    public PayloadWriter I32(int value) => U32(unchecked((uint)value));
    public PayloadWriter U64(ulong value) { Span<byte> b = stackalloc byte[8]; BinaryPrimitives.WriteUInt64LittleEndian(b, value); return Bytes(b); }
    public PayloadWriter Bytes(ReadOnlySpan<byte> value) { _stream.Write(value); return this; }
    public PayloadWriter Text(string? value, int? width = null)
    {
        var bytes = Encoding.ASCII.GetBytes(value ?? "");
        if (width is null)
        {
            if (bytes.Length > short.MaxValue) throw new InvalidDataException("Text exceeds wire capacity.");
            U16((ushort)bytes.Length);
            return Bytes(bytes);
        }
        if (bytes.Length > width.Value) throw new InvalidDataException("Text exceeds fixed wire capacity.");
        Bytes(bytes);
        return Bytes(new byte[width.Value - bytes.Length]);
    }
    public byte[] ToArray() => _stream.ToArray();
    public WireMessage Message(ushort opcode, bool encrypted = false, bool massive = false) => new(opcode, ToArray(), encrypted, massive);
}
internal sealed class PayloadReader(ReadOnlyMemory<byte> memory)
{
    private int _position;
    public int Remaining => memory.Length - _position;
    public ReadOnlySpan<byte> Take(int count)
    {
        if (count < 0 || count > Remaining) throw new InvalidDataException("Truncated wire payload.");
        var value = memory.Span.Slice(_position, count);
        _position += count;
        return value;
    }
    public byte U8() => Take(1)[0];
    public ushort U16() => BinaryPrimitives.ReadUInt16LittleEndian(Take(2));
    public short I16() => unchecked((short)U16());
    public uint U32() => BinaryPrimitives.ReadUInt32LittleEndian(Take(4));
    public int I32() => unchecked((int)U32());
    public ulong U64() => BinaryPrimitives.ReadUInt64LittleEndian(Take(8));
    public byte[] Bytes(int count) => Take(count).ToArray();
    public string Text() => Encoding.ASCII.GetString(Take(I16()));
    public void End() { if (Remaining != 0) throw new InvalidDataException("Unexpected trailing wire data."); }
}
