using Microsoft.Extensions.Logging;
namespace SroExtCert.Desktop.Services;

internal sealed class ActivityLoggerProvider(Action<string> append) : ILoggerProvider
{
    public ILogger CreateLogger(string categoryName) => new ActivityLogger(append);
    public void Dispose() { }
    private sealed class ActivityLogger(Action<string> append) : ILogger
    {
        public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
        public bool IsEnabled(LogLevel level) => level >= LogLevel.Information;
        public void Log<TState>(LogLevel level, EventId id, TState state, Exception? error, Func<TState, Exception?, string> formatter)
        {
            if (IsEnabled(level)) append(DateTime.Now.ToString("HH:mm:ss") + "  " + formatter(state, error).Replace('\r', ' ').Replace('\n', ' '));
        }
    }
}
