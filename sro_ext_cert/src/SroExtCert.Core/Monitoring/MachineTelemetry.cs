using SroExtCert.Protocol;
namespace SroExtCert.Monitoring;

internal sealed record PercentSample(int Current, int Minimum, int Maximum, int Mean)
{
    internal static PercentSample Read(PayloadReader input)
    {
        var values = new[] { input.I32(), input.I32(), input.I32(), input.I32() };
        if (values.Any(v => v is < -1 or > 100)) throw new InvalidDataException("Invalid machine percentage.");
        return new(values[0], values[1], values[2], values[3]);
    }
}
internal sealed record MachineTelemetry(short NodeId, DateTimeOffset ReceivedAt, Guid SourceSession, short? Reporter,
    PercentSample Cpu, PercentSample Memory, uint ProcessorCount, IReadOnlyList<PercentSample> Cores);
