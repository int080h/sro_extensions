namespace SroExtCert.Configuration;

internal sealed class ServiceOptions
{
    public string ConfigurationFile { get; set; } = "certification.json";
    public string Protocol { get; set; } = "ISROR2015";
    public string? ListenAddress { get; set; }
    public int? ListenPort { get; set; }
    public int MaxConnections { get; set; } = 128;
    public int HandshakeTimeoutSeconds { get; set; } = 30;
}
