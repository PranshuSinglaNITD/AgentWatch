#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace std;

int main() {
    CreateDirectoryW(L"test_watch_dir", nullptr);

    const string payload(2 * 1024 * 1024, 'X');
    vector<vector<unsigned char>> leak_store;

    cout << "StressAgent running for 25s (PID: " << GetCurrentProcessId() << ")...\n";

    for (int sec = 1; sec <= 25; ++sec) {
        leak_store.emplace_back(8 * 1024 * 1024, 0xAB);

        for (int burst = 0; burst < 5; ++burst) {
            ofstream out("test_watch_dir/simulated_brain.log", ios::binary | ios::trunc);
            out.write(payload.data(), static_cast<streamsize>(payload.size()));
            out.flush();
            this_thread::sleep_for(chrono::milliseconds(180));
        }

        cout << "Tick " << sec << "/25 | Leaked: " << (sec * 8) << " MB\n";
    }

    cout << "StressAgent finished.\n";
    return 0;
}