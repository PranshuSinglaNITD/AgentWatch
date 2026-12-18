//Implements RAII (Resource Acquisition Is Initialization) around raw Win32 HANDLE objects. Whenever OpenProcess, CreateToolhelp32Snapshot, CreateFileW, or CreateEventW returns a kernel handle, ScopedHandle guarantees CloseHandle() runs automatically when the object leaves scope—even on early returns or exceptions. Copying is deleted so two objects can never double-close the same handle, while move semantics allow returning handles cleanly from functions.

#pragma once

#include "common.hpp"

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle = nullptr) noexcept : handle_(handle) {}
    //this is destrucutor
    ~ScopedHandle() {
        reset();
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    bool valid() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    HANDLE get() const noexcept {
        return handle_;
    }

    void reset(HANDLE new_handle = nullptr) noexcept {
        if (valid()) {
            CloseHandle(handle_);
        }
        handle_ = new_handle;
    }

private:
    HANDLE handle_;
};