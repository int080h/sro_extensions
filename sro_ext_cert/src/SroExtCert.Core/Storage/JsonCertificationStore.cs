using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Extensions.Logging;
using SroExtCert.Configuration;

namespace SroExtCert.Storage;

internal sealed class JsonCertificationStore(string path, ILogger<JsonCertificationStore> logger) : IDisposable
{
    internal static readonly JsonSerializerOptions JsonOptions = new() { PropertyNameCaseInsensitive = true, WriteIndented = true };
    private readonly object _gate = new();
    private JsonObject? _document;
    private byte[]? _digest;
    private FileStream? _lease;
    public string Path { get; } = System.IO.Path.GetFullPath(path);
    public string? LastSaveError { get; private set; }

    public Task<CertificationDocument> LoadAsync(CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        lock (_gate)
        {
            // Also prevents two instances from silently overwriting each other's configuration.
            _lease ??= new FileStream(Path + ".lock", FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            var bytes = File.ReadAllBytes(Path);
            using var stream = new StreamReader(new MemoryStream(bytes), detectEncodingFromByteOrderMarks: true);
            var node = JsonNode.Parse(stream.ReadToEnd(), new JsonNodeOptions { PropertyNameCaseInsensitive = true }) as JsonObject
                ?? throw new InvalidDataException("Configuration must be a JSON object.");
            var data = node.Deserialize<CertificationDocument>(JsonOptions) ?? throw new InvalidDataException("Configuration is empty.");
            ConfigurationValidator.Validate(data);
            _document = node;
            _digest = SHA256.HashData(bytes);
            return Task.FromResult(data);
        }
    }

    public bool TryUpdateShard(short id, string property, JsonNode value)
    {
        lock (_gate)
        {
            if (_document is null || _digest is null) return false;
            if (property is not ("name" or "maxUser")) return false;
            var candidate = (JsonObject)_document.DeepClone();
            var shard = candidate["shards"]!.AsArray().Single(p => p!["id"]!.GetValue<short>() == id)!;
            shard[property] = value.DeepClone();
            return TryReplaceDocument(candidate, _digest);
        }
    }

    public bool TryReplaceDocument(JsonObject candidate, ReadOnlySpan<byte> expectedDigest)
    {
        lock (_gate)
        {
            string? temporary = null;
            try
            {
                if (_document is null || _digest is null) throw new InvalidOperationException("Configuration is not loaded.");
                LastSaveError = null;
                if (!SHA256.HashData(File.ReadAllBytes(Path)).AsSpan().SequenceEqual(expectedDigest))
                {
                    LastSaveError = "The configuration changed on disk. Reload it before saving.";
                    return false;
                }
                var data = candidate.Deserialize<CertificationDocument>(JsonOptions)!;
                ConfigurationValidator.Validate(data);
                var bytes = JsonSerializer.SerializeToUtf8Bytes(candidate, JsonOptions);
                temporary = Path + "." + Guid.NewGuid().ToString("N") + ".tmp";
                using (var output = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.WriteThrough))
                {
                    output.Write(bytes);
                    output.Flush(flushToDisk: true);
                }
                var backupDirectory = System.IO.Path.Combine(System.IO.Path.GetDirectoryName(Path)!, "backups");
                Directory.CreateDirectory(backupDirectory);
                var backup = System.IO.Path.Combine(backupDirectory, $"certification-{DateTime.UtcNow:yyyyMMdd-HHmmssfff}-{Guid.NewGuid():N}.json");
                File.Replace(temporary, Path, backup);
                _document = (JsonObject)candidate.DeepClone();
                _digest = SHA256.HashData(bytes);
                return true;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or JsonException or InvalidOperationException)
            {
                // Do not log JSON or connection strings.
                LastSaveError = ex is InvalidDataException ? ex.Message : "The file could not be saved. Check write access, disk space, and backup folder permissions.";
                logger.LogError("Could not save certification configuration: {ErrorType}. Previous configuration retained.", ex.GetType().Name);
                return false;
            }
            finally
            {
                if (temporary is not null)
                {
                    try { File.Delete(temporary); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                }
            }
        }
    }

    public void Dispose() { lock (_gate) { _lease?.Dispose(); _lease = null; } }
}
