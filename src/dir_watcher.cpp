//Runs a dedicated background worker thread watching a directory tree asynchronously using ReadDirectoryChangesW with an OVERLAPPED structure and a DWORD-aligned 64 KB buffer.

//Why async OVERLAPPED instead of synchronous blocking: A synchronous call blocks forever if no files change, making Ctrl+C unable to join the thread cleanly. Here, WaitForMultipleObjects waits on two kernel events simultaneously: stop_event_ (signaled on shutdown) and io_event_ (signaled when Windows writes file notifications).

//Safe cancellation: On shutdown, CancelIoEx followed by GetOverlappedResult(..., TRUE) guarantees the Windows kernel stops accessing the local buffer and OVERLAPPED struct before the worker thread exits its stack frame.

//Thread-safe producer-consumer handoff: Alerts are pushed into alert_queue_ guarded by a mutex and drained once per tick by the main thread.
#include "telemetry.hpp"

DirWatcher::DirWatcher(wstring directory_path, size_t rewrite_threshold, double window_sec)
    : directory_path_(move(directory_path)),
      rewrite_threshold_(rewrite_threshold),
      window_sec_(window_sec),
      running_(false) {}

DirWatcher::~DirWatcher() {
    stop();
}

DWORD WINAPI DirWatcher::thread_entry(LPVOID param) {
    auto* self = static_cast<DirWatcher*>(param);
    self->worker_loop();
    return 0;
}

bool DirWatcher::start() {
    if (running_.load()) {
        return true;
    }

    stop_event_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!stop_event_.valid()) {
        return false;
    }

    running_.store(true);
    worker_.reset(CreateThread(nullptr, 0, &DirWatcher::thread_entry, this, 0, nullptr));
    if (!worker_.valid()) {
        running_.store(false);
        stop_event_.reset();
        return false;
    }

    return true;
}

void DirWatcher::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (stop_event_.valid()) {
        SetEvent(stop_event_.get());
    }
    if (worker_.valid()) {
        WaitForSingleObject(worker_.get(), INFINITE);
        worker_.reset();
    }
    stop_event_.reset();
}

vector<FileAlert> DirWatcher::drain_alerts() {
    vector<FileAlert> drained;
    ScopedLock lock(queue_lock_);
    while (!alert_queue_.empty()) {
        drained.push_back(move(alert_queue_.front()));
        alert_queue_.pop();
    }
    return drained;
}

void DirWatcher::worker_loop() {
    ScopedHandle dir_handle(CreateFileW(
        directory_path_.c_str(),
        FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
        nullptr));

    if (!dir_handle.valid()) {
        return;
    }

    ScopedHandle io_event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!io_event.valid()) {
        return;
    }

    alignas(DWORD) unsigned char buffer[65536];
    unordered_map<string, deque<chrono::steady_clock::time_point>> file_hits;
    unordered_map<string, chrono::steady_clock::time_point> last_alert;

    while (running_.load()) {
        ResetEvent(io_event.get());
        OVERLAPPED ov{};
        ov.hEvent = io_event.get();

        BOOL ok = ReadDirectoryChangesW(
            dir_handle.get(),
            buffer,
            sizeof(buffer),
            TRUE,
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_FILE_NAME,
            nullptr,
            &ov,
            nullptr);

        if (!ok) {
            break;
        }

        HANDLE events[2] = {stop_event_.get(), io_event.get()};
        DWORD wait_res = WaitForMultipleObjects(2, events, FALSE, INFINITE);

        if (wait_res == WAIT_OBJECT_0) {
            CancelIo(dir_handle.get());
            DWORD dummy = 0;
            GetOverlappedResult(dir_handle.get(), &ov, &dummy, TRUE);
            break;
        }

        if (wait_res != WAIT_OBJECT_0 + 1) {
            break;
        }

        DWORD bytes_transferred = 0;
        if (!GetOverlappedResult(dir_handle.get(), &ov, &bytes_transferred, FALSE) || bytes_transferred == 0) {
            continue;
        }

        auto now = chrono::steady_clock::now();
        DWORD offset = 0;

        while (true) {
            if (offset > bytes_transferred ||
                bytes_transferred - offset < FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName)) {
                break;
            }

            auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer + offset);

            if (info->Action == FILE_ACTION_MODIFIED || info->Action == FILE_ACTION_ADDED) {
                size_t wchar_len = info->FileNameLength / sizeof(WCHAR);
                if (offset + FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName) +
                        info->FileNameLength > bytes_transferred) {
                    break;
                }
                wstring wname(info->FileName, wchar_len);
                string fname = wide_to_ascii(wname);

                auto& hits = file_hits[fname];
                hits.push_back(now);

                while (!hits.empty() &&
                       chrono::duration<double>(now - hits.front()).count() > window_sec_) {
                    hits.pop_front();
                }

                if (hits.size() >= rewrite_threshold_) {
                    bool cooldown_ok = true;
                    auto it = last_alert.find(fname);
                    if (it != last_alert.end()) {
                        cooldown_ok = chrono::duration<double>(now - it->second).count() >= 3.0;
                    }
                    if (cooldown_ok) {
                        last_alert[fname] = now;
                        ScopedLock lock(queue_lock_);
                        alert_queue_.push(FileAlert{fname, hits.size(), window_sec_});
                    }
                }
            }

            if (info->NextEntryOffset == 0) {
                break;
            }
            offset += info->NextEntryOffset;
        }
    }
}