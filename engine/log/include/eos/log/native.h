#pragma once

#include <cstddef>
#include <string>

namespace eos::log {

// Options for the native logging backend. The backend runs quill's writer
// thread so console and file I/O never block the render or job threads.
struct NativeBackendOptions {
	// Mirror records to the console (stderr).
	bool console = true;
	// Rotating log file. An empty path disables file output.
	std::string file;
	// Rotation threshold and backup count for the file sink.
	std::size_t maxFileBytes = 8u << 20;
	std::size_t maxBackupFiles = 3;
};

// Installs the native backend and replaces the default stderr backend. Returns
// false when the backend is unavailable, which is the normal case on the web.
// Idempotent: a second call after a successful install returns true.
bool installNative(const NativeBackendOptions& options = {});

// Flushes pending records, restores the default stderr backend and stops the
// writer thread. Safe to call when installNative() returned false.
void shutdownNative();

} // namespace eos::log
