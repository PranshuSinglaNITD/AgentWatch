//Defines the shared data contracts (ProcessMetrics, AnomalyAlert, FileAlert) and the public interfaces for ProcessMonitor and DirWatcher. Keeping headers separate from .cpp implementation files makes the build modular and easy to navigate.
#pragma once

#include "common.hpp"
#include "ring_buffer.hpp"
#include "scopped_handle.hpp"

class CriticalSection {
public:
    CriticalSection() noexcept {
        InitializeCriticalSection(&cs_);
    }

    ~CriticalSection() {
        DeleteCriticalSection(&cs_);
    }

    CriticalSection(const CriticalSection&) = delete;
    CriticalSection& operator=(const CriticalSection&) = delete;

    void lock() noexcept {
        EnterCriticalSection(&cs_);
    }

    void unlock() noexcept {
        LeaveCriticalSection(&cs_);
    }

private:
    CRITICAL_SECTION cs_;
};

class ScopedLock {
public:
    explicit ScopedLock(CriticalSection& cs) noexcept : cs_(cs) {
        cs_.lock();
    }

    ~ScopedLock() {
        cs_.unlock();
    }

    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;

private:
    CriticalSection& cs_;
};

struct ProcessMetrics {
    DWORD pid = 0;
    DWORD ppid = 0;
    string name;
    double rss_mb = 0.0;
    double private_mb = 0.0;
    double write_kb_s = 0.0;
    double write_ops_s = 0.0;
};

struct AnomalyAlert {
    string type;
    DWORD pid = 0;
    string process_name;
    string detail;
};

struct FileAlert {
    string filename;
    size_t writes_in_window = 0;
    double window_sec = 0.0;
};

class ProcessMonitor {
public:
    ProcessMonitor(
        unordered_set<wstring> root_targets,
        double io_spike_kb_s = 5120.0,
        double leak_growth_mb = 25.0);

    void sample_all(vector<ProcessMetrics>& out_metrics, vector<AnomalyAlert>& out_alerts);
    double sample_self_mb() const;

private:
    struct IoBaseline {
        uint64_t write_bytes = 0;
        uint64_t write_ops = 0;
        chrono::steady_clock::time_point timestamp;
    };

    struct DiscoveredProc {
        DWORD pid = 0;
        DWORD ppid = 0;
        wstring name;
    };

    vector<DiscoveredProc> discover_process_tree() const;

    unordered_set<wstring> root_targets_;
    double io_spike_kb_s_;
    double leak_growth_mb_;
    unordered_map<DWORD, IoBaseline> io_history_;
    unordered_map<DWORD, RingBuffer> ram_windows_;
    unordered_map<DWORD, chrono::steady_clock::time_point> last_leak_alert_;
};

class DirWatcher {
public:
    DirWatcher(wstring directory_path, size_t rewrite_threshold = 10, double window_sec = 5.0);
    ~DirWatcher();

    bool start();
    void stop();
    vector<FileAlert> drain_alerts();

private:
    static DWORD WINAPI thread_entry(LPVOID param);
    void worker_loop();

    wstring directory_path_;
    size_t rewrite_threshold_;
    double window_sec_;
    atomic<bool> running_;
    ScopedHandle stop_event_;
    ScopedHandle worker_;
    CriticalSection queue_lock_;
    queue<FileAlert> alert_queue_;
};