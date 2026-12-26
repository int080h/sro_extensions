using SroExtCert.Domain;
using SroExtCert.Protocol;
using SroExtCert.Runtime;
using SroExtCert.Services;
using SroExtCert.Transport;
using System.Net;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using SroExtCert.Configuration;
using SroExtCert.Storage;
using SroExtCert.Logging;
namespace SroExtCert;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length == 1 && args[0] is "--help" or "-h")
        {
            Console.WriteLine("sro_ext_cert - JSON-backed Silkroad certification service");
            Console.WriteLine("Options: --validate, --config <path>, --listen <IPv4>, --port <1-65535>, --protocol <ISROR2015|VSRO188>, --version");
            Console.WriteLine("Defaults come from appsettings.json and certification.json beside the executable.");
            return 0;
        }
        if (args.Length == 1 && args[0] == "--version")
        {
            Console.WriteLine(typeof(Program).Assembly.GetName().Version);
            return 0;
        }
        try
        {
            var options = new ServiceOptions();
            var settings = new ConfigurationBuilder().SetBasePath(AppContext.BaseDirectory)
                .AddJsonFile("appsettings.json", optional: true).Build();
            settings.GetSection("Cert").Bind(options);
            var validate = false;
            for (var i = 0; i < args.Length; i++)
            {
                var argument = args[i];
                if (argument == "--validate") { validate = true; continue; }
                if (i + 1 >= args.Length) throw new ArgumentException("Unknown or incomplete option; use --help.");
                var value = args[++i];
                switch (argument)
                {
                    case "--config": options.ConfigurationFile = value; break;
                    case "--listen": options.ListenAddress = value; break;
                    case "--port": options.ListenPort = int.Parse(value); break;
                    case "--protocol": options.Protocol = value; break;
                    default: throw new ArgumentException("Unknown option; use --help.");
                }
            }
            if (options.Protocol is not ("ISROR2015" or "VSRO188")) throw new ArgumentException("Protocol must be ISROR2015 or VSRO188.");
            if (options.ListenAddress is not null && (!IPAddress.TryParse(options.ListenAddress, out var ip) || ip.AddressFamily != System.Net.Sockets.AddressFamily.InterNetwork))
                throw new ArgumentException("Listen address must be IPv4.");
            if (options.ListenPort is < 1 or > 65535 || options.MaxConnections is < 1 or > 4096 || options.HandshakeTimeoutSeconds is < 1 or > 300)
                throw new ArgumentException("Invalid port, connection limit, or handshake timeout.");
            var path = Path.GetFullPath(options.ConfigurationFile, AppContext.BaseDirectory);
            var builder = Host.CreateApplicationBuilder(new HostApplicationBuilderSettings { Args = [], ContentRootPath = AppContext.BaseDirectory });
            builder.Logging.ClearProviders();
            builder.Logging.AddConfiguration(settings.GetSection("Logging"));
            builder.Logging.AddSimpleConsole(p => { p.SingleLine = true; p.TimestampFormat = "yyyy-MM-dd HH:mm:ss "; });
            builder.Logging.AddProvider(new DailyFileLoggerProvider(Path.Combine(AppContext.BaseDirectory, "logs")));
            builder.Services.AddSingleton(options);
            builder.Services.AddSingleton(p => new JsonCertificationStore(path, p.GetRequiredService<ILogger<JsonCertificationStore>>()));
            builder.Services.AddSingleton(p =>
            {
                var store = p.GetRequiredService<JsonCertificationStore>();
                return new Topology(store.LoadAsync().GetAwaiter().GetResult(), store);
            });
            builder.Services.AddSingleton(new CertificateEncoder(options.Protocol == "VSRO188"));
            builder.Services.AddSingleton<CertificationProtocol>();
            builder.Services.AddSingleton<TcpCertServer>();
            if (!validate) builder.Services.AddHostedService<CertWorker>();
            using var host = builder.Build();
            if (validate)
            {
                var topology = host.Services.GetRequiredService<Topology>();
                Console.WriteLine($"Valid configuration: {topology.Nodes.Count} bodies, {topology.Configuration.ServerCords.Count} cords, {topology.Shards.Count} shard(s); protocol {options.Protocol}.");
                return 0;
            }
            await host.RunAsync();
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"Startup failed ({ex.GetType().Name}). Check configuration, address/port availability, and file permissions. Use --validate and --help.");
            if (ex is InvalidDataException || ex.GetType() == typeof(ArgumentException))
                Console.Error.WriteLine(ex.Message);
            if (ex is System.Text.Json.JsonException json)
                Console.Error.WriteLine($"Invalid JSON field at {json.Path ?? "$"}, line {json.LineNumber}, byte {json.BytePositionInLine}.");
            return ex is ArgumentException or FormatException or OverflowException ? 2 : 1;
        }
    }
}
