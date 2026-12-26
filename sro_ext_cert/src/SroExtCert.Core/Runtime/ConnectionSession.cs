using System.Net;
using SroExtCert.Protocol;
namespace SroExtCert.Runtime;

internal sealed class ConnectionSession(IPEndPoint remote)
{
    public Guid Id { get; } = Guid.NewGuid();
    public IPEndPoint Remote { get; } = remote;
    public SecureChannel Channel { get; } = new(ChannelRole.Server);
    public short? CertifiedNode { get; set; }
    public DateTimeOffset NextStatusQuery { get; set; } = DateTimeOffset.MaxValue;
    public DateTimeOffset NextMachineQuery { get; set; } = DateTimeOffset.MinValue;
    public Dictionary<int, (short Node, DateTimeOffset SentAt)> MachineQueries { get; } = [];
    public DateTimeOffset NextProcessQuery { get; set; } = DateTimeOffset.MinValue;
    public Dictionary<int, (short Node, DateTimeOffset SentAt, long Ticks)> ProcessQueries { get; } = [];
}
