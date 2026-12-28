#pragma once

#include <cstdint>
#include <windows.h>

namespace bl {

// 零堆分配、8 字节 Windows 原生 SRWLOCK 非递归互斥锁（替代 std::mutex，摆脱 libwinpthread）
class WinMutex {
public:
    constexpr WinMutex() noexcept = default;
    WinMutex(const WinMutex&) = delete;
    WinMutex& operator=(const WinMutex&) = delete;

    void lock() noexcept { AcquireSRWLockExclusive(&lock_); }
    void unlock() noexcept { ReleaseSRWLockExclusive(&lock_); }
    SRWLOCK* native_handle() noexcept { return &lock_; }

private:
    SRWLOCK lock_ = SRWLOCK_INIT;
};

class WinLockGuard {
public:
    explicit WinLockGuard(WinMutex& m) noexcept : m_(m) { m_.lock(); }
    ~WinLockGuard() noexcept { m_.unlock(); }
    WinLockGuard(const WinLockGuard&) = delete;
    WinLockGuard& operator=(const WinLockGuard&) = delete;

private:
    WinMutex& m_;
};

// 8 字节 Windows 原生 CONDITION_VARIABLE（替代 std::condition_variable）
class WinCondVar {
public:
    constexpr WinCondVar() noexcept = default;
    WinCondVar(const WinCondVar&) = delete;
    WinCondVar& operator=(const WinCondVar&) = delete;

    void notify_one() noexcept { WakeConditionVariable(&cv_); }
    void notify_all() noexcept { WakeAllConditionVariable(&cv_); }

    // 必须在持有 m 锁状态下调用；返回时仍持有 m 锁
    template <class Pred>
    bool wait_for_ms(WinMutex& m, DWORD timeout_ms, Pred&& pred) {
        if (pred()) return true;
        const ULONGLONG deadline = GetTickCount64() + timeout_ms;
        while (!pred()) {
            ULONGLONG now = GetTickCount64();
            if (now >= deadline) return false;
            DWORD rem = static_cast<DWORD>(deadline - now);
            SleepConditionVariableSRW(&cv_, m.native_handle(), rem, 0);
        }
        return true;
    }

private:
    CONDITION_VARIABLE cv_ = CONDITION_VARIABLE_INIT;
};

} // namespace bl
