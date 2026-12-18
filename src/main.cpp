#include "telemetry.hpp"

atomic<bool> g_running{true};

void handle_signal(int) {
    g_running.store(false);
}

int main(int argc, char* argv[]) {
    signal(SIGINT, handle_signal);

    wstring watch_dir = L".";
    if (argc >= 2) {
        string arg = argv[1];
        watch_dir = wstring(arg.begin(), arg.end());
    }

    const unordered_set<wstring> targets = {
        L"code.exe",
        L"antigravity.exe",
        L"language_server.exe",
        L"agy.exe",
        L"node.exe",
        L"stress_agent.exe"
    };

    ProcessMonitor monitor(targets, 5120.0, 25.0);
    DirWatcher watcher(watch_dir, 10, 5.0);
    watcher.start();

    ofstream csv("agentwatch_trace.csv");
    csv << "elapsed_s,pid,ppid,process,rss_mb,private_mb,write_kb_s,write_ops_s\n";

    auto start_time = chrono::steady_clock::now();
    vector<ProcessMetrics> metrics;
    vector<AnomalyAlert> proc_alerts;

    cout << "AgentWatch Active | Watching directory: " << wide_to_ascii(watch_dir)
         << " | Press Ctrl+C to stop\n";

    while (g_running.load()) {
        monitor.sample_all(metrics, proc_alerts);
        auto file_alerts = watcher.drain_alerts();

        double elapsed_s = chrono::duration<double>(chrono::steady_clock::now() - start_time).count();
        double total_rss_mb = 0.0;
        double total_write_mb_s = 0.0;

        sort(metrics.begin(), metrics.end(), [](const ProcessMetrics& a, const ProcessMetrics& b) {
            return a.rss_mb > b.rss_mb;
        });

        cout << "\n================================================================================\n";
        cout << left << setw(8) << "PID"
             << setw(8) << "PPID"
             << setw(22) << "PROCESS"
             << right << setw(12) << "RSS (MB)"
             << setw(14) << "WRITE (KB/s)"
             << setw(12) << "WR OPS/s" << "\n";

        size_t shown = 0;
        for (const auto& m : metrics) {
            total_rss_mb += m.rss_mb;
            total_write_mb_s += m.write_kb_s / 1024.0;

            csv << fixed << setprecision(2)
                << elapsed_s << "," << m.pid << "," << m.ppid << ","
                << m.name << "," << m.rss_mb << "," << m.private_mb << ","
                << m.write_kb_s << "," << m.write_ops_s << "\n";

            if (shown < 12) {
                cout << left << setw(8) << m.pid
                     << setw(8) << m.ppid
                     << setw(22) << m.name.substr(0, 21)
                     << right << fixed << setprecision(1)
                     << setw(12) << m.rss_mb
                     << setw(14) << m.write_kb_s
                     << setw(12) << m.write_ops_s << "\n";
                ++shown;
            }
        }

        csv.flush();

        cout << "Tracked: " << metrics.size()
             << " | Total RSS: " << fixed << setprecision(1) << total_rss_mb << " MB"
             << " | Total Write: " << setprecision(2) << total_write_mb_s << " MB/s"
             << " | Watchdog RAM: " << setprecision(2) << monitor.sample_self_mb() << " MB\n";

        for (const auto& a : proc_alerts) {
            cout << "[ALERT][" << a.type << "] PID " << a.pid
                 << " (" << a.process_name << "): " << a.detail << "\n";
        }

        for (const auto& f : file_alerts) {
            cout << "[ALERT][FILE_REWRITE_LOOP] " << f.filename
                 << " modified " << f.writes_in_window
                 << " times in " << fixed << setprecision(1) << f.window_sec << "s\n";
        }

        for (int i = 0; i < 10 && g_running.load(); ++i) {
            this_thread::sleep_for(chrono::milliseconds(100));
        }
    }

    watcher.stop();
    csv.close();
    cout << "\nAgentWatch stopped cleanly. Trace saved to agentwatch_trace.csv\n";
    return 0;
}