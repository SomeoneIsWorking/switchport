#include "switchport/kernel/alarm.h"

namespace switchport::kernel {

Alarm::Alarm() = default;
Alarm::~Alarm() = default;

void Alarm::sleep_until(std::unique_lock<std::mutex> &lock, std::chrono::steady_clock::time_point until) {
  rung_.wait_until(lock, until);
}

void Alarm::ring() {
  rung_.notify_one();
}

} // namespace switchport::kernel
