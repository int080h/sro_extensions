using System.Text.Json.Serialization;
using SroExtCert.Domain;

namespace SroExtCert.Configuration;

internal sealed class CertificationDocument
{
    [JsonRequired] public int SchemaVersion { get; set; }
    [JsonRequired] public List<NamedEntry> Content { get; set; } = [];
    [JsonRequired] public List<NamedEntry> Modules { get; set; } = [];
    [JsonRequired] public List<DivisionSettings> Divisions { get; set; } = [];
    [JsonRequired] public List<FarmSettings> Farms { get; set; } = [];
    [JsonRequired] public List<FarmContentSettings> FarmContent { get; set; } = [];
    [JsonRequired] public List<ShardSettings> Shards { get; set; } = [];
    [JsonRequired] public List<MachineSettings> ServerMachines { get; set; } = [];
    [JsonRequired] public List<NodeSettings> ServerBodies { get; set; } = [];
    [JsonRequired] public List<CordSettings> ServerCords { get; set; } = [];
}
