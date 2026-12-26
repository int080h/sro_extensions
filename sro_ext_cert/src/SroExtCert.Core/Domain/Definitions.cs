namespace SroExtCert.Domain;

// Configuration contains identifiers only. Runtime state lives in Topology.
internal sealed record NamedEntry
{
    public byte Id { get; init; }
    public string Name { get; init; } = "";
}
internal sealed record DivisionSettings
{
    public byte Id { get; init; }
    public string Name { get; init; } = "";
    public string? DbConfig { get; init; }
}
internal sealed record FarmSettings
{
    public byte Id { get; init; }
    public byte DivisionId { get; init; }
    public string Name { get; init; } = "";
    public string? DbConfig { get; init; }
}
internal sealed record FarmContentSettings
{
    public int Id { get; init; }
    public byte FarmId { get; init; }
    public byte ContentId { get; init; }
}
internal sealed record ShardSettings
{
    public short Id { get; init; }
    public byte FarmId { get; init; }
    public byte ContentId { get; init; }
    public string Name { get; init; } = "";
    public string? DbConfig { get; init; }
    public string? LogDbConfig { get; init; }
    public short MaxUser { get; init; }
}
internal sealed record MachineSettings
{
    public int Id { get; init; }
    public byte? DivisionId { get; init; }
    public string Name { get; init; } = "";
    public string PublicIp { get; init; } = "";
    public string PrivateIp { get; init; } = "";
}
internal sealed record NodeSettings
{
    public short Id { get; init; }
    public byte? DivisionId { get; init; }
    public byte? FarmId { get; init; }
    public short? ShardId { get; init; }
    public int MachineId { get; init; }
    public byte ModuleId { get; init; }
    public byte ModuleType { get; init; }
    public short? CertifierId { get; init; }
    public short ListenerPort { get; init; }
}
internal sealed record CordSettings
{
    public int Id { get; init; }
    public short OutletId { get; init; }
    public short InletId { get; init; }
    public byte BindType { get; init; }
}
