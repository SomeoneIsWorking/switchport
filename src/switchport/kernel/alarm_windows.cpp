#include "switchport/kernel/alarm.h"

#include <array>
#include <ratio>
#include <system_error>

#include <windows.h>

namespace switchport::kernel {

namespace {

HANDLE made(HANDLE handle, const char *what) {
  if (handle == nullptr) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), what);
  }
  return handle;
}

} // namespace

Alarm::Alarm()
    : rung_(made(CreateEventW(nullptr, FALSE, FALSE, nullptr), "make an event")),
      timer_(made(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS),
                  "make a timer")) {}

Alarm::~Alarm() {
  CloseHandle(timer_);
  CloseHandle(rung_);
}

void Alarm::sleep_until(std::unique_lock<std::mutex> &lock, std::chrono::steady_clock::time_point until) {
  using Ticks = std::chrono::duration<LONGLONG, std::ratio<1, 10'000'000>>;
  const auto left = std::chrono::ceil<Ticks>(until - std::chrono::steady_clock::now());
  if (left.count() <= 0) {
    return;
  }
  const LARGE_INTEGER due{.QuadPart = -left.count()};
  SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE);
  const std::array<HANDLE, 2> either = {rung_, timer_};
  lock.unlock();
  WaitForMultipleObjects(either.size(), either.data(), FALSE, INFINITE);
  lock.lock();
}

void Alarm::ring() {
  SetEvent(rung_);
}

} // namespace switchport::kernel
