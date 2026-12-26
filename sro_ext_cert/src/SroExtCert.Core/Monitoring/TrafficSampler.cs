namespace SroExtCert.Monitoring;

internal sealed record TrafficPoint(DateTimeOffset Time, double ReceivedKiB, double SentKiB, int DirectSessions, int ReportedRunning)
{
    public int Starting { get; init; }
    public int Warnings { get; init; }
    public int StableCords { get; init; }
    public double? OverlapJobs { get; init; }
    public double? CpuMaximum { get; init; }
    public double? MemoryMaximum { get; init; }
    public double? RoundTripMaximum { get; init; }
}
internal sealed class TrafficSampler
{
    private MonitorSnapshot? _last;
    private DateTimeOffset? _time;
    private readonly Queue<TrafficPoint> _points = new();
    public IReadOnlyList<TrafficPoint> Points => _points.ToArray();
    public void Reset() { _last = null; _time = null; _points.Clear(); }
    public TrafficPoint? Sample(MonitorSnapshot snapshot, DateTimeOffset now)
    {
        if (!snapshot.Running) return null;
        if (_last?.StartedAt != snapshot.StartedAt) Reset();
        var seconds = _time.HasValue ? (now - _time.Value).TotalSeconds : 0;
        if (seconds <= 0) { _last = snapshot; _time = now; return null; }
        var point = new TrafficPoint(now, seconds > 0 ? Math.Max(0, snapshot.ReceivedBytes - (_last?.ReceivedBytes ?? 0)) / 1024d / seconds : 0,
            seconds > 0 ? Math.Max(0, snapshot.SentBytes - (_last?.SentBytes ?? 0)) / 1024d / seconds : 0, snapshot.Sessions.Count,
            snapshot.Nodes.Values.Count(p => p.SourceConnected && p.Report?.State == 5 && (p.Report.SourceSession is null || now - p.Report.ReceivedAt < TimeSpan.FromSeconds(5))));
        bool Active(NodeObservation node) => node.SourceConnected && node.Report is { } report && (report.SourceSession is null || now - report.ReceivedAt < TimeSpan.FromSeconds(5));
        var machines = snapshot.Machines.Values.Where(m => ServiceBoardProjection.Fresh(snapshot, m.SourceSession, m.ReceivedAt)).ToArray();
        var probes = snapshot.Processes.Values.Where(p => ServiceBoardProjection.Fresh(snapshot, p.SourceSession, p.ReceivedAt)).ToArray();
        point = point with { Starting = snapshot.Nodes.Values.Count(n => Active(n) && n.Report!.State is 1 or 2 or 3 or 4), Warnings = snapshot.Nodes.Values.Count(n => Active(n) && n.Report!.State is 6 or 7 or 8),
            StableCords = snapshot.Cords.Values.Count(c => c.State == 2 && c.SourceSession is Guid source && ServiceBoardProjection.Fresh(snapshot, source, c.ReceivedAt)),
            OverlapJobs = probes.Length == 0 ? null : probes.Sum(p => (double)p.OverlapJobs), CpuMaximum = machines.Where(m => m.Cpu.Current >= 0).Select(m => (double?)m.Cpu.Current).Max(), MemoryMaximum = machines.Where(m => m.Memory.Current >= 0).Select(m => (double?)m.Memory.Current).Max(), RoundTripMaximum = probes.Select(p => (double?)p.RoundTripMilliseconds).Max() };
        _points.Enqueue(point); while (_points.Count > 480 || (_points.Count > 1 && now - _points.Peek().Time > TimeSpan.FromMinutes(2))) _points.Dequeue();
        _last = snapshot; _time = now; return point;
    }
}
