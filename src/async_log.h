#pragma once
#include <cstdint>
#include <cstddef>

namespace eu4_log {

constexpr uint32_t kInvalidChannel = 0xFFFFFFFFu;
constexpr uint32_t kMaxChannels    = 16u;

// Initialize logger state (loader-lock safe: does NOT spawn threads in DllMain).
void InitAsyncLogger();

// Starts the background drain thread if not yet started (call outside DllMain).
void StartBackgroundDrainThread();

// Register (or retrieve existing) channel ID for a file path.
uint32_t RegisterChannel(const char* path);

// Enqueue a single line (CRLF appended automatically) into a registered channel.
// Lock-free on the hot path; never calls CreateFileA/CloseHandle on caller thread.
void AppendLine(uint32_t channel_id, const char* line);

// Convenience: register-on-demand by path and enqueue line.
void AppendLinePath(const char* path, const char* line);

// Flush all pending SPSC ring records to disk synchronously (safe for tests / checkpoints).
void FlushAll();

// Shutdown logger. When process_terminating == true (DLL_PROCESS_DETACH with lpvReserved != nullptr),
// does NOT wait on background thread; performs a direct synchronous raw WriteFile drain instead.
void ShutdownAsyncLogger(bool process_terminating);

struct LoggerStats {
    uint64_t enqueued_lines = 0;
    uint64_t flushed_lines  = 0;
    uint64_t dropped_lines  = 0;
    uint64_t sync_fallbacks = 0;
    uint32_t active_threads = 0;
    uint32_t active_channels = 0;
};

LoggerStats GetLoggerStats();

} // namespace eu4_log
