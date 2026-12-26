using Microsoft.Extensions.Logging;

namespace SroExtCert.Logging;

internal sealed class DailyFileLoggerProvider : ILoggerProvider
{
    private readonly string _directory;
    private readonly object _gate = new();
    public DailyFileLoggerProvider(string directory)
    {
        _directory = directory;
        Directory.CreateDirectory(directory);
    }
    public ILogger CreateLogger(string categoryName) => new FileLogger(this, categoryName);
    public void Dispose() { }

    private sealed class FileLogger(DailyFileLoggerProvider owner, string category) : ILogger
    {
        public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
        public bool IsEnabled(LogLevel logLevel) => logLevel != LogLevel.None;
        public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
        {
            if (!IsEnabled(logLevel)) return;
            var now = DateTimeOffset.Now;
            var message = formatter(state, exception).Replace('\r', ' ').Replace('\n', ' ');
            var line = $"{now:O} [{logLevel}] {category}: {message}";
            if (exception is not null) line += $" ({exception.GetType().Name})";
            lock (owner._gate)
            {
                try { File.AppendAllText(Path.Combine(owner._directory, $"sro_ext_cert-{now:yyyyMMdd}.log"), line + Environment.NewLine); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                { Console.Error.WriteLine("Unable to append Cert log file; check disk space and permissions."); }
            }
        }
    }
}
