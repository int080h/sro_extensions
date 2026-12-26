using System.Net;
using System.Net.Sockets;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Extensions.Logging.Abstractions;
using SroExtCert.Domain;
using SroExtCert.Protocol;
using SroExtCert.Runtime;
using SroExtCert.Storage;
using SroExtCert.Transport;
using SroExtCert.Editing;
using SroExtCert.Monitoring;

internal static class Checks
{
    private static int _assertions;
    private const string Fixture = """
    {
      "schemaVersion":1,
      "content":[{"id":1,"name":"Test"}],
      "modules":[{"id":1,"name":"Certification"},{"id":2,"name":"GlobalManager"},{"id":3,"name":"MachineManager"},{"id":4,"name":"FarmManager"},{"id":5,"name":"SR_ShardManager"}],
      "divisions":[{"id":1,"name":"Test","dbConfig":null}],
      "farms":[{"id":1,"divisionId":1,"name":"Test","dbConfig":"fixture-db"}],
      "farmContent":[{"id":1,"farmId":1,"contentId":1}],
      "shards":[{"id":1,"farmId":1,"contentId":1,"name":"Test","dbConfig":null,"logDbConfig":null,"maxUser":100}],
      "serverMachines":[{"id":1,"divisionId":1,"name":"Test","publicIp":"127.0.0.1","privateIp":"127.0.0.1"}],
      "serverBodies":[
        {"id":1,"machineId":1,"moduleId":1,"listenerPort":32000},
        {"id":2,"machineId":1,"moduleId":2,"divisionId":1,"certifierId":1,"listenerPort":15880},
        {"id":3,"machineId":1,"moduleId":3,"divisionId":1,"certifierId":2,"listenerPort":32002},
        {"id":4,"machineId":1,"moduleId":4,"divisionId":1,"farmId":1,"certifierId":2,"listenerPort":15882},
        {"id":5,"machineId":1,"moduleId":5,"divisionId":1,"farmId":1,"shardId":1,"certifierId":4,"listenerPort":15883}
      ],
      "serverCords":[{"id":1,"outletId":2,"inletId":1,"bindType":1}]
    }
    """;

    private static async Task<int> Main(string[] args)
    {
        try
        {
            if (args.Length == 3 && args[0] == "--baseline") await CompareAsync(args[1], int.Parse(args[2]));
            else if (args.Length == 3 && args[0] == "--probe")
            {
                using var peer = await Peer.ConnectAsync(args[1], int.Parse(args[2]), args[1]);
                Assert(Canonical(await peer.CertifyAsync(args[1])).Length > 100, "External certificate decoded");
            }
            else
            {
                await ConfigurationAsync();
                await PersistenceAsync();
                await EditorAsync();
                await SetupPlansAsync();
                await MonitoringAsync();
                await RequestsAsync();
                await MachineStatisticsAsync();
                await ProcessStatisticsAsync();
                await LimitsAsync();
                await LegacyAsync();
                Codec();
            }
            Console.WriteLine($"PASS: {_assertions} certification checks.");
            return 0;
        }
        catch (Exception ex) { Console.Error.WriteLine($"FAIL: {ex.GetType().Name}: {ex.Message}\n{ex.StackTrace}"); return 1; }
    }
    private static void Assert(bool condition, string description)
    {
        if (!condition) throw new InvalidOperationException(description);
        _assertions++;
    }

    private sealed class Workspace : IDisposable
    {
        public string DirectoryPath { get; } = Path.Combine(Path.GetTempPath(), "sro-cert-check-" + Guid.NewGuid().ToString("N"));
        public string ConfigPath => Path.Combine(DirectoryPath, "certification.json");
        public Workspace(string json = Fixture) { Directory.CreateDirectory(DirectoryPath); File.WriteAllText(ConfigPath, json); }
        public void Dispose() => Directory.Delete(DirectoryPath, recursive: true);
    }
    private sealed class Harness : IDisposable
    {
        public JsonCertificationStore Store { get; }
        public Topology Topology { get; private set; } = null!;
        public CertificationProtocol Protocol { get; private set; } = null!;
        private readonly bool _legacy;
        public Harness(string path, bool legacy = false) { Store = new(path, NullLogger<JsonCertificationStore>.Instance); _legacy = legacy; }
        public async Task LoadAsync()
        {
            Topology = new(await Store.LoadAsync(), Store);
            Protocol = new(Topology, new CertificateEncoder(_legacy), NullLogger<CertificationProtocol>.Instance);
        }
        public void Dispose() => Store.Dispose();
    }

    private static async Task ConfigurationAsync()
    {
        using var workspace = new Workspace();
        using (var app = new Harness(workspace.ConfigPath))
        {
            await app.LoadAsync();
            Assert(app.Topology.Nodes.Count == 5 && app.Topology.Root.Id == 1, "Topology resolves root");
            Assert(app.Topology.ManagerFor("GlobalManager", 1) == 2 && app.Topology.ManagerFor("MachineManager", 1) == 3, "Derived manager ownership");
            Assert(app.Topology.NodeStates[1] == 5 && app.Topology.NodeStates[2] == 0, "Runtime states initialize independently");
            using var second = new JsonCertificationStore(workspace.ConfigPath, NullLogger<JsonCertificationStore>.Instance);
            try { await second.LoadAsync(); throw new Exception("Concurrent ownership accepted"); } catch (IOException) { _assertions++; }
        }
        Action<JsonObject>[] invalid = [
            p=>p["schemaVersion"]=2,
            p=>p["modules"]!.AsArray().Add(p["modules"]![0]!.DeepClone()),
            p=>p["serverBodies"]![1]!["machineId"]=999,
            p=>p["serverBodies"]![0]!["certifierId"]=2,
            p=>p["serverCords"]![0]!["inletId"]=999,
            p=>p["serverMachines"]![0]!["publicIp"]="bad",
            p=>p["shards"]![0]!["maxUser"]=0,
            p=>p["farms"]=null,
            p=>p.Remove("modules"),
            p=>p["serverBodies"]![0]!["listenerPort"]=40000,
            p=>p["serverBodies"]![1]!.AsObject().Remove("certifierId")
        ];
        foreach (var mutate in invalid)
        {
            var node = (JsonObject)JsonNode.Parse(Fixture)!; mutate(node); File.WriteAllText(workspace.ConfigPath, node.ToJsonString());
            using var app = new Harness(workspace.ConfigPath);
            try { await app.LoadAsync(); throw new Exception("Invalid configuration accepted"); }
            catch (Exception ex) when (ex is InvalidDataException or JsonException) { _assertions++; }
        }
    }

    private static async Task MonitoringAsync()
    {
        using var workspace = new Workspace();
        using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        var data = app.Topology.Configuration;
        var monitor = new RuntimeMonitor();
        var preview = TopologyProjection.Create(data, monitor.Capture());
        Assert(preview.Nodes.All(p => p.Health == HealthKind.Unknown), "Configuration preview does not invent live status");
        Assert(preview.Nodes.Select(p => p.Id).Distinct().Count() == 5 && preview.Edges.Count(p => p.Certifier) == 4, "Projection includes every node and certifier edge");
        Assert(preview.Nodes.All(p => p.X >= 0 && p.Y >= 0 && p.X + 184 <= preview.Width && p.Y + 72 <= preview.Height), "Diagram bounds contain every card");
        Assert(TopologyProjection.StartupOrder(preview).IndexOf("Certification", StringComparison.Ordinal) < TopologyProjection.StartupOrder(preview).IndexOf("GlobalManager", StringComparison.Ordinal), "Startup order places parents first");
        monitor.Started(1, "127.0.0.1", 32000);
        var session = Guid.NewGuid(); monitor.Opened(session, "127.0.0.1"); monitor.Certified(session, 2);
        var live = TopologyProjection.Create(data, monitor.Capture());
        Assert(live.Nodes.Single(p => p.Id == 1).Health == HealthKind.Running, "Local Cert state is observed");
        Assert(live.Nodes.Single(p => p.Id == 2).Status == "Certified", "Certificate alone does not imply running");
        Assert(live.Nodes.Single(p => p.Id == 4).Status == "No report", "Unreported child remains unknown");
        monitor.NodeReported(4, 5, session, 2); monitor.CordReported(1, 2, session, 2);
        monitor.NodeReported(1,8,session,2);
        Assert(monitor.Capture().Nodes[1].Report?.State==5&&monitor.Capture().Nodes[1].Report?.SourceSession is null,"Remote reports cannot override directly observed local listener state");
        var observed = monitor.Capture(); var projection = TopologyProjection.Create(data, observed);
        Assert(projection.Nodes.Single(p => p.Id == 4).Health == HealthKind.Running && projection.Nodes.Single(p => p.Id == 4).Reporter == 2, "Reported state retains its source");
        Assert(projection.Edges.Single(p => p.CordId == 1).Health == HealthKind.Running, "Stable connection report is displayed");
        var sampler = new TrafficSampler(); var now = DateTimeOffset.UtcNow;
        Assert(sampler.Sample(observed, now) is null, "Traffic sampler waits for an actual interval");
        monitor.Traffic(received: 2048, sent: 4096, messages: 3);
        var rate = sampler.Sample(monitor.Capture(), now.AddSeconds(2))!;
        Assert(rate.ReceivedKiB == 1 && rate.SentKiB == 2, "Traffic uses measured byte deltas and elapsed time");
        Assert(observed.ReceivedBytes == 0, "Published snapshots remain immutable after new traffic");
        var diagnostics = DiagnosticReport.Create(data, monitor.Capture(), sampler.Points).ToJsonString();
        Assert(!diagnostics.Contains("fixture-db") && !diagnostics.Contains("dbConfig", StringComparison.OrdinalIgnoreCase), "Diagnostics exclude downstream database settings");
        monitor.Closed(session);
        var stale = TopologyProjection.Create(data, monitor.Capture());
        Assert(stale.Nodes.Single(p => p.Id == 4).Health == HealthKind.Historical, "Losing the reporter invalidates current child health");
        Assert(stale.Nodes.Single(p => p.Id == 2).Status == "Disconnected", "Direct connection loss is distinguished from process exit");
        Assert(stale.Edges.Single(p => p.CordId == 1).Health == HealthKind.Unknown, "Disconnected source cannot keep cord health green");
        for (var i = 0; i < 1100; i++) monitor.Issue(Guid.Empty, "Synthetic diagnostic");
        Assert(monitor.Capture().Events.Count == 1000, "Event history is bounded");
        monitor.Stopped(); Assert(!monitor.Capture().Running, "Monitor records listener shutdown");
        Assert(sampler.Sample(monitor.Capture(), now.AddSeconds(4)) is null, "Stopped services do not fabricate traffic samples");
        monitor.Started(1, "127.0.0.1", 32001);
        Assert(monitor.Capture().ReceivedBytes == 0 && monitor.Capture().Nodes.Count == 1, "New listener session resets old observations");
        Assert(sampler.Sample(monitor.Capture(), now.AddSeconds(5)) is null, "Sampler resets across listener restarts");
    }

    private static async Task EditorAsync()
    {
        using var workspace = new Workspace();
        var initial = JsonNode.Parse(File.ReadAllText(workspace.ConfigPath))!.AsObject();
        initial["sourceDatabase"] = "fixture-source"; File.WriteAllText(workspace.ConfigPath, initial.ToJsonString());
        var editor = ConfigurationEditor.Open(workspace.ConfigPath);
        Assert(!editor.IsDirty, "Editor starts clean");
        var section = EditorSchema.Section("shards");
        var shard = (JsonObject)editor.Document["shards"]![0]!.DeepClone();
        shard["name"] = "Guided edit"; shard["dbConfig"] = "Server=fixture;Database=fixture;UID=test;PWD=private-value";
        editor.Apply(section, 1, shard);
        Assert(editor.IsDirty && editor.Changes().Count == 2, "Editor stages named changes");
        Assert(!string.Join(" ", editor.Changes()).Contains("private-value"), "Review masks database credentials");
        await editor.SaveAsync();
        Assert(!editor.IsDirty && File.ReadAllText(workspace.ConfigPath).Contains("Guided edit"), "Editor commits and resets draft");
        Assert(editor.Document["sourceDatabase"]!.GetValue<string>() == "fixture-source", "Editor preserves metadata");
        Assert(Directory.GetFiles(Path.Combine(workspace.DirectoryPath, "backups")).Length == 1, "Editor creates backup");
        var content = EditorSchema.Section("content"); var extra = editor.NewRow(content); extra["name"] = "Extra";
        editor.Apply(content, null, extra);
        Assert(editor.Document["content"]!.AsArray().Count == 2, "Guided add assigns a new ID");
        editor.Delete(content, extra["id"]!.GetValue<int>());
        Assert(editor.Document["content"]!.AsArray().Count == 1, "Unreferenced record removal");
        var snapshot = editor.Document.ToJsonString();
        try { editor.Delete(content, 1); throw new Exception("Referenced record removed"); } catch (InvalidDataException) { _assertions++; }
        Assert(editor.Document.ToJsonString() == snapshot, "Invalid removal leaves draft intact");
        var renamed = (JsonObject)editor.Document["shards"]![0]!.DeepClone(); renamed["id"] = 2;
        editor.Apply(section, 1, renamed);
        Assert(editor.Document["serverBodies"]!.AsArray().OfType<JsonObject>().Where(n => n["shardId"] is not null).All(n => n["shardId"]!.GetValue<int>() == 2), "Shard ID change cascades to all assigned servers");
        renamed["id"] = 1; editor.Apply(section, 2, renamed);
        var machine = (JsonObject)editor.Document["serverMachines"]![0]!.DeepClone(); machine["publicIp"] = "invalid-ip";
        try { editor.Apply(EditorSchema.Section("serverMachines"), 1, machine); throw new Exception("Invalid machine applied"); } catch (InvalidDataException) { _assertions++; }
        var updated = (JsonObject)editor.Document["shards"]![0]!.DeepClone(); updated["maxUser"] = 321; editor.Apply(section, 1, updated);
        using (var owner = new JsonCertificationStore(workspace.ConfigPath, NullLogger<JsonCertificationStore>.Instance))
        {
            await owner.LoadAsync();
            try { await editor.SaveAsync(); throw new Exception("Editor saved active service file"); } catch (IOException) { _assertions++; }
        }
        File.AppendAllText(workspace.ConfigPath, " ");
        try { await editor.SaveAsync(); throw new Exception("Editor overwrote external edit"); } catch (IOException) { _assertions++; }
        Assert(editor.IsDirty, "Failed editor save preserves draft");
        editor.Reload(); Assert(!editor.IsDirty, "Reload discards draft explicitly");
        Assert(EditorSchema.Sections.Length == 9 && EditorSchema.Lookup(editor.Document, "serverBodies", 2).Contains("GlobalManager"), "Guided relationship names resolve");
        var modules = EditorSchema.Section("modules"); var module = editor.NewRow(modules); module["name"] = "AgentServer"; editor.Apply(modules, null, module);
        var nodes = EditorSchema.Section("serverBodies"); var node = editor.NewRow(nodes);
        Assert(node["certifierId"]!.GetValue<int>() == 4 && node["farmId"]!.GetValue<int>() == 1, "New node suggests compatible parent and scope");
        var collision = (JsonObject)node.DeepClone(); collision["listenerPort"] = 15880;
        try { editor.Apply(nodes, null, collision); throw new Exception("Duplicate node endpoint accepted"); } catch (InvalidDataException) { _assertions++; }
        editor.Apply(nodes, null, node); Assert(editor.Document["serverBodies"]!.AsArray().Count == 6, "Guided node defaults form a valid addition");
    }

    private static async Task PersistenceAsync()
    {
        using var workspace = new Workspace();
        using (var app = new Harness(workspace.ConfigPath))
        {
            await app.LoadAsync();
            Assert(app.Topology.RenameShard(1, "Renamed"), "Name saved");
            Assert(app.Topology.ResizeShard(1, 222), "Capacity saved");
            Assert(!app.Topology.ResizeShard(1, 0) && !app.Topology.ResizeShard(1, 222), "Invalid/no-op capacity rejected");
            Assert(!app.Topology.RenameShard(1, new string('x', 32)), "Oversize name rejected");
            Assert(Directory.GetFiles(Path.Combine(workspace.DirectoryPath, "backups")).Length == 2, "Two durable backups");
        }
        using (var app = new Harness(workspace.ConfigPath))
        {
            await app.LoadAsync();
            Assert(app.Topology.Shards[1].Name == "Renamed" && app.Topology.Shards[1].MaxUser == 222, "Updates survive restart");
            var data = JsonNode.Parse(File.ReadAllText(workspace.ConfigPath))!;
            Assert(data["farms"]![0]!["dbConfig"]!.GetValue<string>() == "fixture-db", "Unrelated settings preserved");
            Assert(data["serverBodies"]![0]!["state"] is null, "Runtime fields not persisted");
            File.AppendAllText(workspace.ConfigPath, " ");
            var bytes = File.ReadAllBytes(workspace.ConfigPath);
            Assert(!app.Topology.ResizeShard(1, 333), "External edit blocks update");
            Assert(app.Topology.Shards[1].MaxUser == 222 && bytes.SequenceEqual(File.ReadAllBytes(workspace.ConfigPath)), "Conflict preserves state");
        }
        using var failure = new Workspace();
        using var failingApp = new Harness(failure.ConfigPath);
        await failingApp.LoadAsync();
        File.WriteAllText(Path.Combine(failure.DirectoryPath, "backups"), "block-directory");
        var original = File.ReadAllBytes(failure.ConfigPath);
        Assert(!failingApp.Topology.ResizeShard(1, 333), "Backup error rejects save");
        Assert(failingApp.Topology.Shards[1].MaxUser == 100 && original.SequenceEqual(File.ReadAllBytes(failure.ConfigPath)), "Failed save preserves disk and memory");
        Assert(Directory.GetFiles(failure.DirectoryPath, "*.tmp").Length == 0, "Temporary file cleaned");
    }

    private static Task SetupPlansAsync()
    {
        using var workspace = new Workspace();
        var editor = ConfigurationEditor.Open(workspace.ConfigPath);
        foreach (var section in EditorSchema.Sections)
        {
            var row = (JsonObject)editor.Document[section.Key]![0]!.DeepClone();
            if (section.Key == "serverBodies" && row["moduleType"] is null) row["moduleType"] = 0;
            var oldId = row["id"]!.GetValue<int>(); var newId = section.Fields[0].Maximum <= 255 ? 100 : 1000;
            row["id"] = newId; editor.Apply(section, oldId, row);
            foreach (var owner in EditorSchema.Sections)
                foreach (var reference in owner.Fields.Where(f => f.Reference == section.Key))
                    Assert(editor.Document[owner.Key]!.AsArray().OfType<JsonObject>().All(r => r[reference.Key]?.GetValue<int>() != oldId), "ID migration updates " + owner.Key + "." + reference.Key);
            row["id"] = oldId; editor.Apply(section, newId, row);
        }
        var snapshot = editor.Document.ToJsonString();
        var duplicate = (JsonObject)editor.Document["modules"]![0]!.DeepClone(); duplicate["id"] = 2;
        try { editor.Apply(EditorSchema.Section("modules"), 1, duplicate); throw new Exception("Colliding ID accepted"); } catch (InvalidDataException) { _assertions++; }
        Assert(snapshot == editor.Document.ToJsonString(), "Rejected ID migration is atomic");
        var complete = (JsonObject)editor.Document.DeepClone();
        complete["modules"]!.AsArray().Add(new JsonObject { ["id"] = 6, ["name"] = "AgentServer" });
        complete["modules"]!.AsArray().Add(new JsonObject { ["id"] = 7, ["name"] = "SR_GameServer" });
        foreach (var role in new[] { (Id: 6, Module: 6), (Id: 7, Module: 7) })
            complete["serverBodies"]!.AsArray().Add(new JsonObject { ["id"] = role.Id, ["moduleId"] = role.Module, ["machineId"] = 1, ["divisionId"] = 1, ["farmId"] = 1, ["shardId"] = 1, ["certifierId"] = 4, ["listenerPort"] = 16000 + role.Id });
        var optimized = ConfigurationPlanner.Optimize(complete);
        Assert(optimized.Changes.Count > 0 && optimized.Proposed["serverCords"]!.AsArray().Count > complete["serverCords"]!.AsArray().Count, "Optimizer restores missing certifier and shard-role links");
        Assert(ConfigurationPlanner.Optimize(optimized.Proposed).Changes.Count == 0, "Setup optimization is idempotent");
        var prepared = optimized.Proposed;
        var clone = ConfigurationPlanner.AddShard(prepared, new(1, 2, "Second shard", 500, 1, 1, 16006));
        var newShard = clone.Proposed["shards"]!.AsArray().OfType<JsonObject>().Single(s => s["id"]!.GetValue<int>() == 2);
        var newNodes = clone.Proposed["serverBodies"]!.AsArray().OfType<JsonObject>().Where(n => n["shardId"]?.GetValue<int>() == 2).ToArray();
        Assert(newShard["maxUser"]!.GetValue<int>() == 500 && newNodes.Length == 3, "Wizard creates a 500-user shard with manager, agent and game-server definitions");
        Assert(newNodes.All(n => n["certifierId"]!.GetValue<int>() == 4 && n["farmId"]!.GetValue<int>() == 1), "Cloned shard servers bind to the selected shared farm manager");
        Assert(newNodes.Select(n => n["listenerPort"]!.GetValue<int>()).Distinct().Count() == 3 && newNodes.All(n => n["listenerPort"]!.GetValue<int>() > 16007), "Wizard skips occupied listener ports");
        var newIds = newNodes.Select(n => n["id"]!.GetValue<int>()).ToHashSet();
        Assert(clone.Proposed["serverCords"]!.AsArray().OfType<JsonObject>().Count(c => newIds.Contains(c["outletId"]!.GetValue<int>()) || newIds.Contains(c["inletId"]!.GetValue<int>())) == 6, "Wizard clones all internal and shared-parent connections");
        Assert(newShard["dbConfig"] is null && newShard["logDbConfig"] is null, "New shard never silently shares its template database settings");
        Assert(complete["shards"]!.AsArray().Count == 1 && File.ReadAllText(workspace.ConfigPath).Contains("\"maxUser\":100"), "Plan previews leave input and disk unchanged");
        var document = clone.Proposed.Deserialize<SroExtCert.Configuration.CertificationDocument>(JsonCertificationStore.JsonOptions)!;
        var diagram = TopologyProjection.Create(document, MonitorSnapshot.Empty);
        Assert(diagram.Groups.Count == 2 && diagram.Groups.All(g => g.NodeIds.Count == 3), "Topology projects separate shard groups and their role ownership");
        Assert(diagram.Nodes.Where(n => n.Shard == 2).All(n => n.Ownership.Contains("Second shard")), "Node ownership labels use configured shard names");
        var board = ServiceBoardProjection.Create(document, MonitorSnapshot.Empty);
        Assert(board.Panels.SelectMany(p => p.NodeIds).Order().SequenceEqual(document.ServerBodies.Select(n => n.Id).Order()), "Service board categorizes every process exactly once");
        Assert(board.Panels.Count(p => p.Kind == ServicePanelKind.Shard) == 2 && board.Panels.Any(p => p.Kind == ServicePanelKind.Machine && p.NodeIds.Contains((short)3)), "Shards and MachineManagers have separate categories");
        Assert(board.Panels.Where(p => p.Kind == ServicePanelKind.Shard).All(p => p.Metrics.Contains("Service type: not reported")), "Shard service mode is not inferred from process state or module type");
        document.Divisions.Add(new SroExtCert.Domain.DivisionSettings { Id = 2, Name = "Second division" });
        var divisions = ServiceBoardProjection.Create(document, MonitorSnapshot.Empty);
        Assert(divisions.Divisions.Count == 2 && divisions.Divisions.Any(d => d.Name == "Second division"), "Service board separates and names configured divisions");
        var beforeFailure = prepared.ToJsonString();
        try { ConfigurationPlanner.AddShard(prepared, new(1, 1, "Duplicate", 500, 1, 1, 16000)); throw new Exception("Duplicate shard ID accepted"); } catch (InvalidDataException) { _assertions++; }
        try { ConfigurationPlanner.AddShard(prepared, new(1, 2, "Bad capacity", 0, 1, 1, 16000)); throw new Exception("Zero capacity accepted"); } catch (InvalidDataException) { _assertions++; }
        Assert(prepared.ToJsonString() == beforeFailure, "Failed setup leaves the original topology intact");
        editor.ApplyPlan(ConfigurationPlan.Create(editor.Document, prepared));
        editor.ApplyPlan(clone);
        Assert(editor.Document["shards"]!.AsArray().Count == 2 && editor.IsDirty, "Applying a setup plan stages its complete transaction");
        try { editor.ApplyPlan(clone); throw new Exception("Stale plan applied"); } catch (InvalidDataException) { _assertions++; }
        Assert(editor.Document["shards"]!.AsArray().Count == 2, "Stale plan cannot duplicate its records");
        return Task.CompletedTask;
    }
    private sealed class Peer : IDisposable
    {
        private readonly TcpClient _client;
        private readonly SecureChannel _channel = new(ChannelRole.Client);
        private readonly Queue<WireMessage> _messages = new();
        private Peer(TcpClient client) => _client = client;
        public static async Task<Peer> ConnectAsync(string address, int port, string? localAddress = null)
        {
            var socket = localAddress is null ? new TcpClient(AddressFamily.InterNetwork) : new TcpClient(new IPEndPoint(IPAddress.Parse(localAddress), 0));
            var peer = new Peer(socket);
            try
            {
                await socket.ConnectAsync(address, port);
                Assert((await peer.ReadAsync(0x2001)).Open().Text() == "Certification", "Identity exchange");
                peer._channel.Trusted = true;
                return peer;
            }
            catch { peer.Dispose(); throw; }
        }
        private async Task FlushAsync()
        {
            foreach (var frame in _channel.Drain()) await _client.GetStream().WriteAsync(frame);
        }
        public async Task SendAsync(WireMessage message) { _channel.Send(message); await FlushAsync(); }
        public async Task<WireMessage> ReadAsync(ushort opcode)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            var buffer = new byte[8192];
            while (true)
            {
                while (_messages.TryDequeue(out var message)) if (message.Opcode == opcode) return message;
                await FlushAsync();
                var size = await _client.GetStream().ReadAsync(buffer, timeout.Token);
                if (size == 0) throw new IOException("Peer disconnected");
                foreach (var message in _channel.Receive(buffer.AsSpan(0, size))) _messages.Enqueue(message);
            }
        }
        public async Task<WireMessage> CertifyAsync(string address)
        {
            await SendAsync(new PayloadWriter().Text("GlobalManager").Text(address).Message(0x6003));
            return await ReadAsync(0xA003);
        }
        public void Dispose() => _client.Dispose();
    }
    private static async Task RequestsAsync()
    {
        using var workspace = new Workspace();
        using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        using var server = new TcpCertServer(NullLogger<TcpCertServer>.Instance);
        using var stop = new CancellationTokenSource();
        server.Start("127.0.0.1", 0);
        var running = server.RunAsync(app.Protocol, 128, TimeSpan.FromSeconds(30), stop.Token);
        try
        {
            using var peer = await Peer.ConnectAsync("127.0.0.1", server.Port);
            var certificate = await peer.CertifyAsync("127.0.0.1");
            Assert(certificate.Massive && Canonical(certificate).Length > 100, "Complete massive certificate");
            await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(2).I32(5).U8(2).Message(0x2005));
            await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(2).U8(2).Message(0x6005));
            var status = (await peer.ReadAsync(0x2005)).Open();
            Assert(status.U8() == 1 && status.U8() == 0 && status.U8() == 1 && status.I16() == 2 && status.I32() == 5 && status.U8() == 2, "Node notification/query");
            await peer.SendAsync(new PayloadWriter().U8(2).U8(0).U8(1).I32(1).I32(2).U8(2).Message(0x2005));
            await peer.SendAsync(new PayloadWriter().U8(2).U8(0).U8(1).I32(1).U8(2).Message(0x6005));
            var cord = (await peer.ReadAsync(0x2005)).Open();
            Assert(cord.U8() == 2 && cord.U8() == 0 && cord.U8() == 1 && cord.I32() == 1 && cord.I32() == 2 && cord.U8() == 2, "Cord notification/query");
            var observed = app.Protocol.Monitor.Capture();
            Assert(observed.Nodes[2].Report?.State == 5 && observed.Nodes[2].SourceConnected, "Real network notification reaches monitor with an active source");
            Assert(observed.Cords[1].State == 2 && observed.ApplicationMessages > 0 && observed.ReceivedBytes > 0 && observed.SentBytes > 0, "Network counters and connection reports are measured");

            var refresh = (await peer.ReadAsync(0x6005)).Open();
            Assert(refresh.U8() == 3 && refresh.U8() == 0, "Cert requests both body and cord status from its certified manager");
            var requestedBodies = new HashSet<short>(); byte marker;
            while ((marker = refresh.U8()) == 1) requestedBodies.Add(refresh.I16());
            Assert(marker == 2 && requestedBodies.SetEquals(new short[] { 2, 3, 4, 5 }), "Status refresh covers the manager's descendants and excludes local Cert");
            Assert(refresh.U8() == 0, "Cord status query section starts correctly");
            var requestedCords = new HashSet<int>();
            while ((marker = refresh.U8()) == 1) requestedCords.Add(refresh.I32());
            refresh.End(); Assert(marker == 2 && requestedCords.Contains(1), "Status refresh requests configured cord IDs");
            await peer.SendAsync(new PayloadWriter().U8(3).U8(0).U8(1).I16(2).I32(5).U8(1).I16(3).I32(5).U8(2).U8(0).U8(1).I32(1).I32(2).U8(2).Message(0x2005, massive: true));
            await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(3).U8(2).Message(0x6005));
            var refreshed = (await peer.ReadAsync(0x2005)).Open();
            Assert(refreshed.U8() == 1 && refreshed.U8() == 0 && refreshed.U8() == 1 && refreshed.I16() == 3 && refreshed.I32() == 5, "Refresh reply updates a previously unreported child through the real transport");
            Assert(app.Protocol.Monitor.Capture().Nodes[3].Report?.ReporterNodeId == 2, "Polled child status retains GlobalManager as reporter");
            var repeated = (await peer.ReadAsync(0x6005)).Open();
            Assert(repeated.U8() == 3, "Status refresh repeats after initial connection rather than stopping at startup");

            var update = new PayloadWriter().I32(42).I16(1).U16(0x6310).I16(1).U8(1).I16(123).Message(0x6008);
            await peer.SendAsync(update);
            var ack = (await peer.ReadAsync(0xA008)).Open();
            Assert(ack.U8() == 1 && ack.I32() == 42 && ack.U16() == 0xA310 && ack.U8() == 1 && ack.I16() == 1 && ack.U8() == 1 && ack.I16() == 123, "Relayed capacity ACK");
            Assert(JsonNode.Parse(File.ReadAllText(workspace.ConfigPath))!["shards"]![0]!["maxUser"]!.GetValue<int>() == 123, "Saved before ACK");
            await peer.SendAsync(new PayloadWriter().I32(43).I16(1).U16(0x6310).I16(1).U8(0).Text("NetworkRename").Message(0x6008));
            var renamed = (await peer.ReadAsync(0xA008)).Open();
            Assert(renamed.U8() == 1 && renamed.I32() == 43 && renamed.U16() == 0xA310 && renamed.U8() == 1 && renamed.I16() == 1 && renamed.U8() == 0 && renamed.Text() == "NetworkRename", "Relayed name ACK");
            await peer.SendAsync(new PayloadWriter().I32(44).I16(1).U16(0x6310).I16(1).U8(1).I16(0).Message(0x6008));
            var rejected = (await peer.ReadAsync(0xA008)).Open();
            Assert(rejected.U8() == 1 && rejected.I32() == 44 && rejected.U16() == 0xA310 && rejected.U8() == 2, "Invalid update protocol failure");

            try { using var blocked = await Peer.ConnectAsync("127.0.0.1", server.Port, "127.0.0.2"); throw new Exception("Unknown source accepted"); }
            catch (IOException) { _assertions++; }
            using (var anonymous = await Peer.ConnectAsync("127.0.0.1", server.Port))
            {
                await anonymous.SendAsync(update);
                try { await anonymous.ReadAsync(0xA008); throw new Exception("Anonymous update accepted"); } catch (IOException) { _assertions++; }
            }
            using (var broken = await Peer.ConnectAsync("127.0.0.1", server.Port))
            {
                await broken.SendAsync(new PayloadWriter().I16(50).U8(1).Message(0x6003));
                try { await broken.ReadAsync(0xA003); throw new Exception("Truncated request accepted"); } catch (IOException) { _assertions++; }
            }
            using var reconnect = await Peer.ConnectAsync("127.0.0.1", server.Port);
            Assert((await reconnect.CertifyAsync("127.0.0.1")).Open().U8() == 1, "Service survives malformed peer");
        }
        finally { stop.Cancel(); await running.WaitAsync(TimeSpan.FromSeconds(5)); }
        Assert(running.IsCompletedSuccessfully, "Shutdown drains active clients");
        Assert(!app.Protocol.Monitor.Capture().Running && app.Protocol.Monitor.Capture().Sessions.Count == 0, "Shutdown clears live sessions in monitoring");
    }
    private static async Task MachineStatisticsAsync()
    {
        using var workspace = new Workspace();
        var fixture = JsonNode.Parse(File.ReadAllText(workspace.ConfigPath))!;
        fixture["serverCords"]!.AsArray().Add(new JsonObject { ["id"] = 2, ["outletId"] = 3, ["inletId"] = 2, ["bindType"] = 1 });
        File.WriteAllText(workspace.ConfigPath, fixture.ToJsonString());
        var original = File.ReadAllBytes(workspace.ConfigPath);
        using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        using var server = new TcpCertServer(NullLogger<TcpCertServer>.Instance);
        using var stop = new CancellationTokenSource(); server.Start("127.0.0.1", 0);
        var running = server.RunAsync(app.Protocol, 128, TimeSpan.FromSeconds(30), stop.Token);
        try
        {
            using var peer = await Peer.ConnectAsync("127.0.0.1", server.Port); await peer.CertifyAsync("127.0.0.1");
            await peer.SendAsync(new PayloadWriter().U8(3).U8(0).U8(1).I16(3).I32(5).U8(2).U8(0).U8(1).I32(2).I32(2).U8(2).Message(0x2005));
            var query = (await peer.ReadAsync(0x6008)).Open(); var token = query.I32();
            Assert(query.I16() == 3 && query.U16() == 0x6304 && query.Remaining == 0, "Read-only native machine stats request is relayed to the running MachineManager");
            PayloadWriter Stats(int route, uint count, int cpu = 12)
            {
                var writer = new PayloadWriter().U8(1).I32(route).U16(0xA304).U8(1);
                foreach (var value in new[] { cpu, 5, 30, 15, 58, 54, 60, 56 }) writer.I32(value);
                writer.U32(count);
                for (var core = 0; core < Math.Min(count, 32); core++) foreach (var value in new[] { 4, 1, 8, 5 }) writer.I32(value);
                return writer;
            }
            async Task Barrier()
            {
                await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(3).U8(2).Message(0x6005));
                await peer.ReadAsync(0x2005);
            }
            await peer.SendAsync(Stats(token, 2).Message(0xA008, massive: true)); await Barrier();
            var snapshot = app.Protocol.Monitor.Capture(); var machine = snapshot.Machines[3];
            Assert(machine.Cpu.Current == 12 && machine.Memory.Current == 58 && machine.Cores.Count == 2 && machine.Reporter == 2, "Native CPU, memory and per-core payload reaches the monitor with its source");
            Assert(machine.Cpu.Minimum == 5 && machine.Cpu.Maximum == 30 && machine.Cpu.Mean == 15, "Native sample order is current, minimum, maximum, mean");
            await peer.SendAsync(Stats(token, 2, 99).Message(0xA008)); await Barrier();
            Assert(app.Protocol.Monitor.Capture().Machines[3].Cpu.Current == 12, "Duplicate or unsolicited relay tokens cannot overwrite a machine sample");
            query = (await peer.ReadAsync(0x6008)).Open(); token = query.I32();
            await peer.SendAsync(Stats(token, 64).Message(0xA008)); await Barrier();
            Assert(app.Protocol.Monitor.Capture().Machines[3].ProcessorCount == 64 && app.Protocol.Monitor.Capture().Machines[3].Cores.Count == 32, "Native 32-core row limit is handled even when processor count is larger");
            Assert(snapshot.Machines[3].ProcessorCount == 2, "Later telemetry does not mutate earlier snapshots");
            query = (await peer.ReadAsync(0x6008)).Open(); token = query.I32();
            await peer.SendAsync(new PayloadWriter().U8(1).I32(token).U16(0xA304).U8(1).I32(12).Message(0xA008)); await Barrier();
            Assert(app.Protocol.Monitor.Capture().Events.Any(e => e.Message.Contains("Invalid machine statistics")), "Truncated optional telemetry is rejected without closing the certification session");
            var diagnostic = DiagnosticReport.Create(app.Topology.Configuration, app.Protocol.Monitor.Capture(), []);
            Assert(diagnostic["machines"]!.AsArray().Count == 1 && !diagnostic.ToJsonString().Contains("fixture-db"), "Diagnostics include safe native machine telemetry without database settings");
            Assert(original.SequenceEqual(File.ReadAllBytes(workspace.ConfigPath)), "Machine statistics queries do not change certification configuration");
            var legacySession = new ConnectionSession(new IPEndPoint(IPAddress.Loopback, 1));
            new MachineTelemetryProtocol(app.Topology, false).Refresh(legacySession, new HashSet<short> { 2, 3 }, DateTimeOffset.UtcNow, app.Protocol.Monitor);
            Assert(legacySession.MachineQueries.Count == 0, "Machine telemetry requests are disabled for the unverified legacy variant");
        }
        finally { stop.Cancel(); await running.WaitAsync(TimeSpan.FromSeconds(5)); }
    }
    private static async Task ProcessStatisticsAsync()
    {
        using var workspace = new Workspace(); using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        using var server = new TcpCertServer(NullLogger<TcpCertServer>.Instance); using var stop = new CancellationTokenSource(); server.Start("127.0.0.1", 0);
        var running = server.RunAsync(app.Protocol, 128, TimeSpan.FromSeconds(30), stop.Token);
        try
        {
            using var peer = await Peer.ConnectAsync("127.0.0.1", server.Port); await peer.CertifyAsync("127.0.0.1");
            await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(2).I32(5).U8(2).Message(0x2005));
            var query = (await peer.ReadAsync(0x6008)).Open(); var token = query.I32();
            Assert(query.I16() == 2 && query.U16() == 0x6300 && query.Remaining == 0, "Native process probe uses an empty read-only faculty-test request");
            await peer.SendAsync(new PayloadWriter().U8(1).I32(token).U16(0xA300).U8(1).U32(7).I32(23).Message(0xA008));
            async Task Barrier()
            {
                await peer.SendAsync(new PayloadWriter().U8(1).U8(0).U8(1).I16(2).U8(2).Message(0x6005)); await peer.ReadAsync(0x2005);
            }
            await Barrier(); var snapshot = app.Protocol.Monitor.Capture(); var probe = snapshot.Processes[2];
            Assert(probe.OverlapJobs == 7 && probe.ReportedUserCount == 23 && probe.RoundTripMilliseconds >= 0 && probe.Reporter == 2, "Correlated probe measures RTT and decodes native workload fields");
            await peer.SendAsync(new PayloadWriter().U8(1).I32(token).U16(0xA300).U8(1).U32(999).I32(999).Message(0xA008)); await Barrier();
            Assert(app.Protocol.Monitor.Capture().Processes[2].OverlapJobs == 7, "Unsolicited or duplicate probes cannot overwrite telemetry");
            var sampler = new TrafficSampler(); var now = DateTimeOffset.UtcNow; sampler.Sample(snapshot, now);
            var point = sampler.Sample(snapshot, now.AddSeconds(1))!;
            Assert(point.OverlapJobs == 7 && point.RoundTripMaximum == probe.RoundTripMilliseconds && point.CpuMaximum is null, "Chart samples real probe data and preserves absent host measurements as missing");
            query = (await peer.ReadAsync(0x6008)).Open(); token = query.I32();
            await peer.SendAsync(new PayloadWriter().U8(1).I32(token).U16(0xA300).U8(1).U32(1).Message(0xA008)); await Barrier();
            Assert(app.Protocol.Monitor.Capture().Events.Any(e => e.Message.Contains("Invalid native process probe")), "Malformed optional probe does not terminate certification");
            Assert(snapshot.Processes[2].OverlapJobs == 7, "Probe snapshots retain immutable previous observations");
        }
        finally { stop.Cancel(); await running.WaitAsync(TimeSpan.FromSeconds(5)); }
    }
    private static async Task LimitsAsync()
    {
        using var workspace = new Workspace();
        using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        using var server = new TcpCertServer(NullLogger<TcpCertServer>.Instance);
        using var stop = new CancellationTokenSource();
        server.Start("127.0.0.1", 0);
        var running = server.RunAsync(app.Protocol, 1, TimeSpan.FromMilliseconds(250), stop.Token);
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            using var first = new TcpClient(); await first.ConnectAsync("127.0.0.1", server.Port);
            var buffer = new byte[8192];
            Assert(await first.GetStream().ReadAsync(buffer, timeout.Token) > 0, "Initial offer sent");
            using var excess = new TcpClient(); await excess.ConnectAsync("127.0.0.1", server.Port);
            Assert(await excess.GetStream().ReadAsync(buffer, timeout.Token) == 0, "Connection limit");
            while (await first.GetStream().ReadAsync(buffer, timeout.Token) > 0) { }
            Assert(true, "Handshake timeout closes connection");
        }
        finally { stop.Cancel(); await running.WaitAsync(TimeSpan.FromSeconds(5)); }
    }
    private static async Task LegacyAsync()
    {
        using var workspace = new Workspace(); using var app = new Harness(workspace.ConfigPath, true); await app.LoadAsync();
        var certificate = new CertificateEncoder(true).Encode(app.Topology, app.Topology.Nodes[2]);
        Assert(certificate.Payload.Length > 2000, "Legacy fixed-field certificate generated");
        var writer = new PayloadWriter();
        new CertificateEncoder(true).WriteNode(writer, new NodeSettings { Id = 0x1234, DivisionId = 2, FarmId = 3, ShardId = 0x4567, MachineId = 0x12345678, ModuleId = 6, ModuleType = 7, CertifierId = 8, ListenerPort = 32000 }, 5);
        Assert(Convert.ToHexString(writer.ToArray()) == "3412020367457856341206070800007D050000000000000000000000000000000000000000000000", "Legacy body golden bytes");
    }
    private static void Codec()
    {
        var shortText = new PayloadReader(new byte[] { 5, 0, 65 });
        try { shortText.Text(); throw new Exception("Truncated string accepted"); } catch (InvalidDataException) { _assertions++; }
        // Standard Blowfish zero-key vector, adapted to Joymax's per-word byte order.
        var cipher = new BlockCipher(new byte[8]);
        Assert(Convert.ToHexString(cipher.Apply(new byte[8], true)) == "4597F94E78DD9861", "Standard cipher known vector");
        Assert(cipher.Apply(cipher.Apply(new byte[] { 1, 2, 3, 4, 5, 6, 7, 8 }, true), false).SequenceEqual(new byte[] { 1, 2, 3, 4, 5, 6, 7, 8 }), "Cipher round trip");
        var server = new SecureChannel(ChannelRole.Server);
        var client = new SecureChannel(ChannelRole.Client);
        for (var pass = 0; pass < 5; pass++)
        {
            foreach (var bytes in server.Drain()) foreach (var value in bytes) client.Receive(new[] { value });
            foreach (var bytes in client.Drain()) foreach (var value in bytes) server.Receive(new[] { value });
        }
        Assert(server.Established && client.Established, "Fragmented handshake");
        server.Trusted = true; client.Trusted = true;
        var payload = Enumerable.Range(0, 10000).Select(p => (byte)p).ToArray();
        server.Send(new WireMessage(0x1234, payload, Massive: true));
        var assembled = new List<WireMessage>();
        foreach (var bytes in server.Drain()) foreach (var value in bytes) assembled.AddRange(client.Receive(new[] { value }));
        Assert(assembled.Count == 1 && assembled[0].Payload.SequenceEqual(payload), "Fragmented multi-frame assembly");
        client.Send(new PayloadWriter().Text("encrypted").Message(0x2222, encrypted: true));
        var incoming = new List<WireMessage>();
        foreach (var bytes in client.Drain()) incoming.AddRange(server.Receive(bytes));
        Assert(incoming.Single().Open().Text() == "encrypted", "Encrypted application message");
    }

    private static string Canonical(WireMessage message)
    {
        var input = message.Open(); var values = new List<object>();
        Assert(input.U8() == 1 && input.U8() == 3, "Certificate envelope");
        for (var i = 0; i < 3; i++) values.Add(Convert.ToHexString(input.Bytes(input.I32())));
        values.Add(Convert.ToHexString(input.Bytes(input.I32())));
        void Section(Action row)
        {
            Assert(input.U8() == 0, "Section start"); byte tag;
            while ((tag = input.U8()) == 1) row();
            Assert(tag == 2, "Section end");
        }
        void B() => values.Add(input.U8()); void S() => values.Add(input.I16()); void I() => values.Add(input.I32()); void Text() => values.Add(input.Text());
        Section(() => { B(); B(); var padding = input.U8(); B(); S(); B(); input.Bytes(padding % 5); S(); S(); S(); I(); input.I32(); });
        Section(() => { B(); Text(); });
        Section(() => { B(); Text(); });
        Section(() => { B(); S(); Text(); Text(); });
        Section(() => { B(); B(); });
        Section(() => { B(); B(); Text(); Text(); });
        Section(() => { I(); B(); Text(); Text(); Text(); input.U16(); S(); });
        Section(() => { I(); S(); var padding = input.U8(); S(); input.I32(); B(); input.I32(); if (padding % 7 == 0) input.U8(); });
        Section(() => { S(); S(); S(); B(); Text(); Text(); Text(); B(); input.U8(); input.I16(); });
        Assert(input.U8() == 0 && input.Remaining == 0, "Certificate entirely parsed");
        return JsonSerializer.Serialize(values);
    }
    private static async Task CompareAsync(string configuration, int port)
    {
        var original = File.ReadAllText(configuration);
        using var workspace = new Workspace(original);
        using var app = new Harness(workspace.ConfigPath); await app.LoadAsync();
        var address = app.Topology.Machines[app.Topology.Root.MachineId].PublicIp;
        using var current = await Peer.ConnectAsync(address, port, address);
        var expected = Canonical(await current.CertifyAsync(address));
        using var server = new TcpCertServer(NullLogger<TcpCertServer>.Instance); using var stop = new CancellationTokenSource();
        server.Start(address, 0);
        var running = server.RunAsync(app.Protocol, 128, TimeSpan.FromSeconds(30), stop.Token);
        try
        {
            using var replacement = await Peer.ConnectAsync(address, server.Port, address);
            Assert(Canonical(await replacement.CertifyAsync(address)) == expected, "Static certificate matches working binary");
        }
        finally { stop.Cancel(); await running.WaitAsync(TimeSpan.FromSeconds(5)); }
        Assert(File.ReadAllText(configuration) == original, "Read-only comparison leaves JSON unchanged");
        Console.WriteLine("Working binary and independent implementation match.");
    }
}

