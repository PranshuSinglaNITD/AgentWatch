# AgentWatch

AgentWatch is a Windows process and directory monitoring tool written in C++20. It discovers a target process tree, periodically records memory and I/O metrics, detects sustained RAM growth and write-I/O spikes, and watches a directory recursively for possible file rewrite loops.

The application prints a live console summary every second and writes process telemetry to `agentwatch_trace.csv`. It is intended for local diagnostics, demonstrations, and controlled stress testing on Windows.

## Features

- Discovers processes and their descendants from configurable root executable names.
- Samples Working Set and private memory usage.
- Measures write-transfer throughput and write-operation throughput.
- Reports I/O spikes using a configurable KB/s threshold.
- Detects sustained RAM growth using a fixed-size sliding ring buffer.
- Watches a directory and all of its subdirectories asynchronously.
- Detects repeated modifications or additions to the same filename.
- Exports process telemetry to an elapsed-time-based CSV row format.
- Uses Windows handles and critical sections for resource and queue management.
- Includes a stress-agent executable for generating memory and file-write activity.

## Requirements

- Windows 10 or later
- A C++20-compatible compiler
- CMake 3.20 or later
- Windows SDK headers and libraries

The project links against `psapi` and `kernel32` for process, memory, I/O, and handle APIs.

## Build

Configure and build the project from the repository root:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The build creates two executables:

- `build\Release\agentwatch.exe`
- `build\Release\stress_agent.exe`

Executable locations can differ depending on the CMake generator and build configuration. For single-config generators, the executables may instead be located directly below `build`.

To build in Debug mode:

```powershell
cmake --build build --config Debug
```

## Running AgentWatch

Run AgentWatch from the directory you want to monitor:

```powershell
.\build\Release\agentwatch.exe
```

To monitor a different directory, pass its path as the first argument:

```powershell
.\build\Release\agentwatch.exe C:\Users\YourName\Project
```

The default watch directory is `.`, meaning the current working directory. Stop AgentWatch with `Ctrl+C`. The application signals the directory watcher, joins its worker thread, closes the CSV file, and prints a clean shutdown message.

## Running the Stress Test

Build and run the stress agent in one terminal:

```powershell
.\build\Release\stress_agent.exe
```

Run AgentWatch in another terminal from a directory that contains `test_watch_dir`:

```powershell
cd C:\Users\YourName\AgentWatch
.\build\Release\agentwatch.exe .
```

The stress agent performs the following actions for 25 seconds:

1. Creates a directory named `test_watch_dir` if it does not already exist.
2. Allocates an additional 8 MB block of memory on each tick.
3. Writes 2 MB to `test_watch_dir\simulated_brain.log` five times per tick.
4. Pauses briefly between each write burst.
5. Prints its PID and approximate additional allocated memory.

This workload is designed to trigger the following default detections:

- A RAM-leak trend after AgentWatch collects at least eight RAM samples.
- A file-rewrite alert after a watched filename reaches ten modifications within five seconds.

The stress agent is not an application crash or memory-corruption test. Its accumulated memory is an intentionally retained workload used to demonstrate monotonic growth detection.

## Default Process Targets

AgentWatch begins process-tree discovery from these executable names:

- `code.exe`
- `antigravity.exe`
- `language_server.exe`
- `agy.exe`
- `node.exe`
- `stress_agent.exe`

Discovery uses a system process snapshot and a breadth-first traversal. Every process descended from a matching root process is also included, regardless of its own executable name. Matching is case-insensitive.

## Detection Rules

### I/O Spike

Process write throughput is calculated between consecutive samples:

```text
write_kb_s = (current write bytes - previous write bytes) / 1024 / elapsed seconds
```

Write operations per second are calculated in the same way using cumulative write-operation counters.

The default I/O alert threshold is `5120 KB/s`, displayed as 5 MB/s. An `IO_SPIKE` alert is emitted when a process's measured write throughput is at least that value.

I/O counters require a baseline sample. A process does not produce write throughput on its first observation.

### RAM Leak Trend

Each tracked process receives a circular ring buffer with a capacity of 15 Working Set measurements.

A RAM-leak alert requires:

- At least eight collected samples.
- Growth from the oldest retained sample to the newest retained sample of at least 25 MB.
- At least 75 percent of consecutive samples satisfying `newer >= older - 0.1 MB`.

The 0.1 MB tolerance filters very small fluctuations while retaining nearly monotonic growth. The default alert cooldown is five seconds per PID.

This heuristic is not proof of a real memory leak. It may also identify intentional caching, loading, compilation, or other legitimate memory growth.

### File Rewrite Loop

The directory watcher starts an asynchronous Windows `ReadDirectoryChangesW` request and waits on:

- A stop event set during shutdown.
- An I/O event set when notifications arrive.

It recursively watches the selected directory and considers modified and added files.

A file alert is generated when the same converted ASCII filename receives at least ten events within five seconds. A filename can trigger no more than once every three seconds.

The default values are:

| Setting | Default |
|---|---:|
| Rewrite threshold | 10 events |
| Window | 5 seconds |
| File alert cooldown | 3 seconds |
| I/O spike threshold | 5120 KB/s |
| RAM growth threshold | 25 MB |
| RAM leak alert cooldown | 5 seconds |
| Ring-buffer capacity | 15 samples |
| Sampling interval | 1000 ms plus processing time |

## Console Output

The console shows:

- PID and parent PID.
- Process executable name.
- Working Set in MB.
- Private memory in MB.
- Current write throughput in KB/s.
- Current write operations per second.
- Tracked-process count.
- Total RSS across displayed metrics.
- Total write throughput.
- AgentWatch's own Working Set.

Only the first 12 processes are printed, ordered by RSS. Metrics for all discovered processes are still collected and written to the CSV file.

Alert examples:

```text
[ALERT][IO_SPIKE] PID 1234 (stress_agent.exe): 6 MB/s write throughput
[ALERT][RAM_LEAK] PID 1234 (stress_agent.exe): +80 MB monotonic growth
[ALERT][FILE_REWRITE_LOOP] simulated_brain.log modified 10 times in 5.0s
```

The exact I/O and memory values depend on process state and Windows sampling behavior.

## CSV Output

AgentWatch creates or overwrites `agentwatch_trace.csv` in the process's current working directory.

CSV header:

```text
elapsed_s,pid,ppid,process,rss_mb,private_mb,write_kb_s,write_ops_s
```

| Column | Description |
|---|---|
| `elapsed_s` | Seconds since AgentWatch started |
| `pid` | Process ID |
| `ppid` | Parent process ID |
| `process` | Process executable name converted to ASCII |
| `rss_mb` | Working Set size in MB |
| `private_mb` | Private memory usage in MB |
| `write_kb_s` | Write throughput in KB/s |
| `write_ops_s` | Write operations per second |

The CSV is flushed after every output cycle. Process names outside printable ASCII are represented using `?` by the shared filename/name conversion helper.

## Project Structure

```text
AgentWatch/
|-- CMakeLists.txt
|-- README.md
|-- agentwatch_trace.csv
|-- include/
|   |-- common.hpp
|   |-- ring_buffer.hpp
|   |-- scopped_handle.hpp
|   `-- telemetry.hpp
|-- src/
|   |-- dir_watcher.cpp
|   |-- main.cpp
|   `-- process_monitor.cpp
|-- tests/
|   `-- stress_agent.cpp
`-- build/
```

### `include/common.hpp`

Contains shared Windows includes and standard-library headers. It also provides:

- `wide_to_ascii()` for rendering wide process and filename strings.
- `to_lower_wide()` for case-insensitive executable-name matching.

### `include/scopped_handle.hpp`

Defines `ScopedHandle`, an RAII wrapper that closes Windows handles. Copy operations are deleted to prevent double-closing, while move operations are supported.

### `include/ring_buffer.hpp`

Defines the fixed-capacity circular buffer used for RAM samples. Its leak heuristic:

- Rejects buffers with fewer than eight samples.
- Requires sufficient oldest-to-newest growth.
- Checks that at least 75 percent of steps are not decreasing.

### `include/telemetry.hpp`

Contains shared alert and metrics structures, `ProcessMonitor`, `DirWatcher`, and the thread synchronization wrappers:

- `CriticalSection`
- `ScopedLock`

### `src/process_monitor.cpp`

Takes process snapshots and discovers matching process trees. It opens processes with `PROCESS_QUERY_LIMITED_INFORMATION`, reads memory counters, reads cumulative I/O counters, calculates throughput deltas, updates ring buffers, and removes exited PIDs from retained history.

### `src/dir_watcher.cpp`

Runs the asynchronous directory worker using:

- `CreateFileW`
- `ReadDirectoryChangesW`
- `CreateEventW`
- `WaitForMultipleObjects`
- `CancelIoEx`
- `GetOverlappedResult`

It uses a critical section to protect the alert queue shared with the main thread.

### `src/main.cpp`

Creates the process monitor and directory watcher, samples every 100 milliseconds in a loop, drains alerts, updates the console and CSV output, and handles `SIGINT` for clean shutdown.

### `tests/stress_agent.cpp`

Generates controlled memory retention and repeated file writes for testing process and directory alerts.

## Build Targets

The CMake project defines:

```text
agentwatch
stress_agent
```

Target `agentwatch` includes `main.cpp`, `process_monitor.cpp`, and `dir_watcher.cpp`. Target `stress_agent` includes `tests/stress_agent.cpp`.

On Windows, CMake links:

- `agentwatch` with `psapi` and `kernel32`
- `stress_agent` with `kernel32`

## Configuration

Core defaults are currently configured in source code.

Change process thresholds in `src/main.cpp`:

```cpp
ProcessMonitor monitor(targets, 5120.0, 25.0);
```

Arguments are:

1. Process-root executable set.
2. I/O spike threshold in KB/s.
3. RAM growth threshold in MB.

Change directory-watcher settings in `src/main.cpp`:

```cpp
DirWatcher watcher(watch_dir, 10, 5.0);
```

Arguments are:

1. Directory path.
2. Rewrite-event threshold.
3. Detection window in seconds.

## Troubleshooting

### CMake cannot find a compiler

Open a developer terminal or configure CMake with a generator and compiler installed for Windows. Verify CMake and the compiler are available in `PATH`.

### The executable is missing

Check the CMake build configuration and list generated executables:

```powershell
Get-ChildItem -Path .\build -Filter *.exe -Recurse
```

### No processes are displayed

Confirm that at least one configured root process is running. Matching is based on executable names in the process snapshot.

### No file alerts appear

Confirm:

- The selected directory exists.
- `stress_agent.exe` is writing inside the watched directory tree.
- The filename produces at least ten modified or added notifications within five seconds.
- The file operation occurs after the directory watcher has started.

### A process is missing from telemetry

The process may have exited, denied access, or not remain alive long enough for a complete memory and I/O sample.

### The CSV is overwritten

`agentwatch_trace.csv` is opened with the default output mode and replaced each time AgentWatch starts.

## Limitations

- The implementation is Windows-specific.
- Results for protected or inaccessible processes may be incomplete.
- Process discovery is snapshot-based and updated on every sampling cycle.
- RAM growth is heuristic rather than definitive leak attribution.
- File alerts depend on notification volume and Windows `ReadDirectoryChangesW` behavior.
- Wide file and process names are converted to a printable ASCII representation for alerts and CSV output.
- The current configuration is source-code based rather than supplied through command-line flags or a configuration file.
