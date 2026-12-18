//Handles BFS process-tree discovery and OS telemetry polling:

//discover_process_tree() takes a single system snapshot (CreateToolhelp32Snapshot), constructs a parent-to-child adjacency list (ppid -> children), seeds a queue with any process matching your target list (code.exe, antigravity.exe, language_server.exe, stress_agent.exe, etc.), and runs Breadth-First Search so spawned child workers are automatically tracked even if they have different executable names.

//sample_all() opens each PID with PROCESS_QUERY_LIMITED_INFORMATION (no admin prompt required), pulls memory (GetProcessMemoryInfo) and cumulative I/O (GetProcessIoCounters), computes per-second throughput deltas, updates the RingBuffer, triggers IO_SPIKE / RAM_LEAK alerts, and garbage-collects maps for exited PIDs so the watchdog itself never leaks memory.

//sample_self_mb() measures AgentWatch's own Working Set so you can benchmark and prove its low overhead.

#include "telemetry.hpp"
ProcessMonitor::ProcessMonitor(
    unordered_set<wstring> root_targets,
    double io_spike_kb_s,
    double leak_growth_mb)
    : root_targets_(move(root_targets)),
      io_spike_kb_s_(io_spike_kb_s),
      leak_growth_mb_(leak_growth_mb) {}

vector<ProcessMonitor::DiscoveredProc> ProcessMonitor::discover_process_tree() const {
    vector<DiscoveredProc> result;

    ScopedHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.valid()) {
        return result;
    }

    unordered_map<DWORD, vector<DWORD>> children;
    unordered_map<DWORD, wstring> names;
    unordered_map<DWORD, DWORD> parents;
    queue<DWORD> q;
    unordered_set<DWORD> visited;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);

    if (Process32FirstW(snapshot.get(), &entry)) {
        do {
            DWORD pid = entry.th32ProcessID;
            DWORD ppid = entry.th32ParentProcessID;
            wstring exe_name = entry.szExeFile;

            names[pid] = exe_name;
            parents[pid] = ppid;
            if (pid != ppid) {
                children[ppid].push_back(pid);
            }

            if (root_targets_.count(to_lower_wide(exe_name)) && !visited.count(pid)) {
                visited.insert(pid);
                q.push(pid);
            }
        } while (Process32NextW(snapshot.get(), &entry));
    }

    while (!q.empty()) {
        DWORD curr = q.front();
        q.pop();

        result.push_back(DiscoveredProc{curr, parents[curr], names[curr]});

        auto it = children.find(curr);
        if (it != children.end()) {
            for (DWORD child : it->second) {
                if (!visited.count(child)) {
                    visited.insert(child);
                    q.push(child);
                }
            }
        }
    }

    return result;
}

void ProcessMonitor::sample_all(
    vector<ProcessMetrics>& out_metrics,
    vector<AnomalyAlert>& out_alerts) {
    out_metrics.clear();
    out_alerts.clear();

    auto now = chrono::steady_clock::now();
    auto procs = discover_process_tree();
    unordered_set<DWORD> active_pids;

    for (const auto& p : procs) {
        ScopedHandle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
        if (!handle.valid()) {
            continue;
        }

        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof(pmc);
        if (!GetProcessMemoryInfo(
                handle.get(),
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                sizeof(pmc))) {
            continue;
        }

        IO_COUNTERS io{};
        if (!GetProcessIoCounters(handle.get(), &io)) {
            continue;
        }

        active_pids.insert(p.pid);

        double write_kb_s = 0.0;
        double write_ops_s = 0.0;

        auto hist_it = io_history_.find(p.pid);
        if (hist_it != io_history_.end()) {
            double dt = chrono::duration<double>(now - hist_it->second.timestamp).count();
            if (dt > 0.0 && io.WriteTransferCount >= hist_it->second.write_bytes) {
                write_kb_s = static_cast<double>(io.WriteTransferCount - hist_it->second.write_bytes) / 1024.0 / dt;
                write_ops_s = static_cast<double>(io.WriteOperationCount - hist_it->second.write_ops) / dt;
            }
        }

        io_history_[p.pid] = IoBaseline{io.WriteTransferCount, io.WriteOperationCount, now};

        ProcessMetrics m;
        m.pid = p.pid;
        m.ppid = p.ppid;
        m.name = wide_to_ascii(p.name);
        m.rss_mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        m.private_mb = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
        m.write_kb_s = write_kb_s;
        m.write_ops_s = write_ops_s;
        out_metrics.push_back(m);

        auto& window = ram_windows_[p.pid];
        window.push(m.rss_mb);

        if (m.write_kb_s >= io_spike_kb_s_) {
            out_alerts.push_back(AnomalyAlert{
                "IO_SPIKE",
                m.pid,
                m.name,
                to_string(static_cast<int>(m.write_kb_s / 1024.0)) + " MB/s write throughput"
            });
        }

        if (window.is_leak_trend(leak_growth_mb_)) {
            bool cooldown_ok = true;
            auto alert_it = last_leak_alert_.find(p.pid);
            if (alert_it != last_leak_alert_.end()) {
                double since = chrono::duration<double>(now - alert_it->second).count();
                cooldown_ok = (since >= 5.0);
            }
            if (cooldown_ok) {
                last_leak_alert_[p.pid] = now;
                double delta = window.newest() - window.oldest();
                out_alerts.push_back(AnomalyAlert{
                    "RAM_LEAK",
                    m.pid,
                    m.name,
                    "+" + to_string(static_cast<int>(delta)) + " MB monotonic growth"
                });
            }
        }
    }

    for (auto it = io_history_.begin(); it != io_history_.end();) {
        if (!active_pids.count(it->first)) {
            ram_windows_.erase(it->first);
            last_leak_alert_.erase(it->first);
            it = io_history_.erase(it);
        } else {
            ++it;
        }
    }
}

double ProcessMonitor::sample_self_mb() const {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
            sizeof(pmc))) {
        return 0.0;
    }
    return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
}