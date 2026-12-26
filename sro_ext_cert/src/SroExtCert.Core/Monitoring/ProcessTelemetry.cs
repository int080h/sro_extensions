namespace SroExtCert.Monitoring;

internal sealed record ProcessTelemetry(short NodeId, DateTimeOffset ReceivedAt, Guid SourceSession, short? Reporter,
    double RoundTripMilliseconds, uint OverlapJobs, int ReportedUserCount);
