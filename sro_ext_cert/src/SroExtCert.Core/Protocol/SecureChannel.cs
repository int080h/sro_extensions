using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;
namespace SroExtCert.Protocol;

internal enum ChannelRole { Server, Client }
internal enum Negotiation { Offer, ClientProof, ServerProof, Acceptance, Established }

// One connection owns this state machine. Its caller serializes all access.
internal sealed class SecureChannel
{
    private readonly ChannelRole _role;
    private Negotiation _step;
    private byte _features;
    private BlockCipher? _cipher;
    private PacketIntegrity? _integrity;
    private byte[] _pending = new byte[8192];
    private int _pendingSize;
    private readonly Queue<byte[]> _output = new();
    private uint _secret, _modulus, _serverPublic, _clientPublic, _shared;
    private ulong _sessionSeed;
    private MemoryStream? _massive;
    private ushort _massiveOpcode;
    private int _partsLeft;
    public bool Trusted { get; set; }
    public bool Established => _step == Negotiation.Established;
    public string Identity { get; set; } = "GlobalManager";

    public SecureChannel(ChannelRole role)
    {
        _role = role;
        _step = role == ChannelRole.Server ? Negotiation.ClientProof : Negotiation.Offer;
        if (role != ChannelRole.Server) return;
        _features = 0x0E;
        var initialKey = RandomNumberGenerator.GetBytes(8);
        _cipher = new BlockCipher(initialKey);
        var countSeed = (uint)RandomNumberGenerator.GetInt32(256);
        var crcSeed = (byte)RandomNumberGenerator.GetInt32(256);
        _integrity = new PacketIntegrity(countSeed, crcSeed);
        _secret = (uint)RandomNumberGenerator.GetInt32(1, int.MaxValue);
        _modulus = 2147483647; // A positive 31-bit prime accepted by the Joymax handshake.
        const uint generator = 5;
        _serverPublic = Power(generator, _secret, _modulus);
        _sessionSeed = BinaryPrimitives.ReadUInt64LittleEndian(RandomNumberGenerator.GetBytes(8));
        Emit(new PayloadWriter().U8(_features).Bytes(initialKey).U32(countSeed).U32(crcSeed)
            .U64(_sessionSeed).U32(generator).U32(_modulus).U32(_serverPublic).Message(0x5000));
    }

    public IEnumerable<byte[]> Drain()
    {
        while (_output.TryDequeue(out var bytes)) yield return bytes;
    }
    public void Send(WireMessage message)
    {
        if (!Established) throw new InvalidOperationException("Application message before handshake completion.");
        if (!message.Massive) { Emit(message); return; }
        if (message.Payload.Length == 0 || message.Payload.Length > 128 * 4089) throw new InvalidDataException("Massive payload outside limits.");
        var segments = (ushort)((message.Payload.Length + 4088) / 4089);
        Emit(new PayloadWriter().U8(1).U16(segments).U16(message.Opcode).U8(0).Message(0x600D));
        for (var start = 0; start < message.Payload.Length; start += 4089)
            Emit(new PayloadWriter().U8(0).Bytes(message.Payload.AsSpan(start, Math.Min(4089, message.Payload.Length - start))).Message(0x600D));
    }
    private void Emit(WireMessage message)
    {
        if (message.Payload.Length > 32767) throw new InvalidDataException("Packet exceeds frame capacity.");
        var encrypt = message.Encrypted || (_role == ChannelRole.Client && message.Opcode is 0x2001 or 0x6100 or 0x6101 or 0x6102 or 0x6103 or 0x6107);
        var wireLength = (ushort)(message.Payload.Length | (encrypt && (_features & 6) != 0 ? 0x8000 : 0));
        var header = new PayloadWriter().U16(wireLength).U16(message.Opcode).U16(0).Bytes(message.Payload).ToArray();
        if (_role == ChannelRole.Client && (_features & 4) != 0)
        {
            var exempt = Trusted || message.Opcode == 0x1001;
            header[4] = exempt ? (byte)0 : _integrity!.NextCount();
            header[5] = exempt ? (byte)0 : _integrity!.Checksum(header);
        }
        if (encrypt && (_features & 2) != 0)
            _output.Enqueue(new PayloadWriter().U16(wireLength).Bytes(_cipher!.Apply(header.AsSpan(2), true)).ToArray());
        else
        {
            BinaryPrimitives.WriteUInt16LittleEndian(header, (ushort)message.Payload.Length);
            _output.Enqueue(header);
        }
    }

    public IReadOnlyList<WireMessage> Receive(ReadOnlySpan<byte> incoming)
    {
        if (_pendingSize + incoming.Length > 1024 * 1024) throw new InvalidDataException("Receive buffer limit.");
        if (_pending.Length < _pendingSize + incoming.Length) Array.Resize(ref _pending, Math.Max(_pending.Length * 2, _pendingSize + incoming.Length));
        incoming.CopyTo(_pending.AsSpan(_pendingSize)); _pendingSize += incoming.Length;
        var messages = new List<WireMessage>();
        var consumed = 0;
        while (_pendingSize - consumed >= 2)
        {
            var sizeWord = BinaryPrimitives.ReadUInt16LittleEndian(_pending.AsSpan(consumed, 2));
            var length = sizeWord & 0x7FFF;
            var encrypted = (sizeWord & 0x8000) != 0 && (_features & 2) != 0;
            var wireSize = encrypted ? 2 + ((length + 11) & ~7) : length + 6;
            if (_pendingSize - consumed < wireSize) break;
            var frame = new byte[length + 6];
            BinaryPrimitives.WriteUInt16LittleEndian(frame, (ushort)length);
            if (encrypted)
                _cipher!.Apply(_pending.AsSpan(consumed + 2, wireSize - 2), false).AsSpan(0, length + 4).CopyTo(frame.AsSpan(2));
            else
                _pending.AsSpan(consumed + 2, length + 4).CopyTo(frame.AsSpan(2));
            consumed += wireSize;
            var opcode = BinaryPrimitives.ReadUInt16LittleEndian(frame.AsSpan(2, 2));
            if (_role == ChannelRole.Server && (_features & 4) != 0)
            {
                var exempt = Trusted || opcode == 0x1001;
                if (frame[4] != (exempt ? 0 : _integrity!.NextCount())) throw new InvalidDataException("Invalid sequence byte.");
                var checksum = frame[5]; frame[5] = 0;
                if (encrypted || ((_features & 6) == 4 && opcode is 0x2001 or 0x6100 or 0x6101 or 0x6102 or 0x6103 or 0x6107))
                    BinaryPrimitives.WriteUInt16LittleEndian(frame, (ushort)(length | 0x8000));
                if (checksum != (exempt ? 0 : _integrity!.Checksum(frame))) throw new InvalidDataException("Invalid checksum byte.");
            }
            var message = new WireMessage(opcode, frame.AsSpan(6).ToArray(), encrypted);
            if (opcode is 0x5000 or 0x9000) Negotiate(message);
            else
            {
                if (!Established) throw new InvalidDataException("Application frame before handshake completion.");
                if (opcode == 0x600D) Assemble(message, messages);
                else messages.Add(message);
            }
        }
        if (consumed > 0)
        {
            _pending.AsSpan(consumed, _pendingSize - consumed).CopyTo(_pending);
            _pendingSize -= consumed;
        }
        return messages;
    }

    private void Assemble(WireMessage message, List<WireMessage> complete)
    {
        var reader = message.Open();
        switch (reader.U8())
        {
            case 1:
                if (_massive is not null) throw new InvalidDataException("Nested massive payload.");
                _partsLeft = reader.U16();
                if (_partsLeft is < 1 or > 128) throw new InvalidDataException("Invalid massive segment count.");
                _massiveOpcode = reader.U16();
                if (reader.U8() != 0) throw new InvalidDataException("Unsupported massive encryption flag.");
                reader.End();
                _massive = new MemoryStream();
                break;
            case 0:
                if (_massive is null || _partsLeft < 1) throw new InvalidDataException("Unexpected massive continuation.");
                if (_massive.Length + reader.Remaining > 128 * 4089) throw new InvalidDataException("Massive payload exceeds limit.");
                _massive.Write(reader.Take(reader.Remaining));
                if (--_partsLeft == 0)
                {
                    complete.Add(new WireMessage(_massiveOpcode, _massive.ToArray(), Massive: true));
                    _massive.Dispose(); _massive = null;
                }
                break;
            default: throw new InvalidDataException("Unknown massive segment marker.");
        }
    }

    private void Negotiate(WireMessage message)
    {
        if (message.Encrypted) throw new InvalidDataException("Encrypted handshake frame.");
        var reader = message.Open();
        if (_role == ChannelRole.Server)
        {
            if (_step == Negotiation.Acceptance && message.Opcode == 0x9000)
            {
                reader.End(); _step = Negotiation.Established; return;
            }
            if (_step != Negotiation.ClientProof || message.Opcode != 0x5000) throw new InvalidDataException("Unexpected client handshake stage.");
            _clientPublic = reader.U32(); var receivedProof = reader.Bytes(8); reader.End();
            _shared = Power(_clientPublic, _secret, _modulus);
            var temporary = new BlockCipher(Transform(Pair(_serverPublic, _clientPublic), _shared, (byte)(_shared & 3)));
            var expected = Transform(Pair(_clientPublic, _serverPublic), _shared, (byte)(_clientPublic & 7));
            if (!CryptographicOperations.FixedTimeEquals(temporary.Apply(receivedProof, false), expected))
                throw new InvalidDataException("Client handshake proof rejected.");
            var signature = temporary.Apply(Transform(Pair(_serverPublic, _clientPublic), _shared, (byte)(_serverPublic & 7)), true);
            Emit(new PayloadWriter().U8(0x10).Bytes(signature).Message(0x5000));
            _cipher = new BlockCipher(Transform(_sessionSeed, _shared, 3));
            _step = Negotiation.Acceptance;
            return;
        }

        if (message.Opcode != 0x5000) throw new InvalidDataException("Unexpected server handshake opcode.");
        var features = reader.U8();
        if (_step == Negotiation.Offer)
        {
            if ((features & ~0x0F) != 0) throw new InvalidDataException("Unsupported server handshake features.");
            _features = features;
            if ((features & 2) != 0) _cipher = new BlockCipher(reader.Take(8));
            if ((features & 4) != 0)
            {
                var seed = reader.U32(); var crc = reader.U32();
                if (crc > 255) throw new InvalidDataException("Invalid checksum seed.");
                _integrity = new PacketIntegrity(seed, (byte)crc);
            }
            if ((features & 8) != 0)
            {
                _sessionSeed = reader.U64(); var generator = reader.U32(); _modulus = reader.U32(); _serverPublic = reader.U32();
                _secret = (uint)RandomNumberGenerator.GetInt32(1, int.MaxValue);
                _clientPublic = Power(generator, _secret, _modulus);
                _shared = Power(_serverPublic, _secret, _modulus);
                _cipher = new BlockCipher(Transform(Pair(_serverPublic, _clientPublic), _shared, (byte)(_shared & 3)));
                var signature = _cipher.Apply(Transform(Pair(_clientPublic, _serverPublic), _shared, (byte)(_clientPublic & 7)), true);
                Emit(new PayloadWriter().U32(_clientPublic).Bytes(signature).Message(0x5000));
                _step = Negotiation.ServerProof;
            }
            else AcceptServer();
            reader.End();
            return;
        }
        if (_step != Negotiation.ServerProof || features != 0x10) throw new InvalidDataException("Unexpected server handshake stage.");
        var proof = reader.Bytes(8); reader.End();
        var expectedProof = _cipher!.Apply(Transform(Pair(_serverPublic, _clientPublic), _shared, (byte)(_serverPublic & 7)), true);
        if (!CryptographicOperations.FixedTimeEquals(proof, expectedProof)) throw new InvalidDataException("Server handshake proof rejected.");
        _cipher = new BlockCipher(Transform(_sessionSeed, _shared, 3));
        AcceptServer();
    }
    private void AcceptServer()
    {
        Emit(new PayloadWriter().Message(0x9000));
        _step = Negotiation.Established;
        Emit(new PayloadWriter().Text(Identity).U8(0).Message(0x2001, encrypted: true));
    }
    private static uint Power(uint number, uint exponent, uint modulus)
    {
        if (modulus < 2 || modulus > int.MaxValue) throw new InvalidDataException("Invalid handshake modulus.");
        return (uint)BigInteger.ModPow(number, exponent, modulus);
    }
    private static ulong Pair(uint low, uint high) => ((ulong)high << 32) | low;
    private static byte[] Transform(ulong value, uint secret, byte salt)
    {
        var block = new byte[8]; BinaryPrimitives.WriteUInt64LittleEndian(block, value);
        for (var i = 0; i < block.Length; i++) block[i] ^= unchecked((byte)(block[i] + (byte)(secret >> ((i % 4) * 8)) + salt));
        return block;
    }
}
