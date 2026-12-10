#pragma once

#include <chrono>
#include <utility>

namespace hsf::menutrace {

// These are inclusive timings of ReShade callbacks on the thread presenting the frame.
// They can overlap a timed Present stage and must not be added to its total.
struct CallbackTimes {
  double motion_ms = 0;
  double status_ms = 0;
  double osd_ms = 0;
};

inline thread_local CallbackTimes callbacks;

inline CallbackTimes TakeCallbacks() {
  return std::exchange(callbacks, CallbackTimes{});
}

class CallbackTimer {
 public:
  CallbackTimer(bool enabled, double& total) : total_(enabled ? &total : nullptr) {
    if (total_) start_ = Clock::now();
  }
  ~CallbackTimer() {
    if (total_) *total_ += std::chrono::duration<double, std::milli>(Clock::now() - start_).count();
  }
  CallbackTimer(const CallbackTimer&) = delete;
  CallbackTimer& operator=(const CallbackTimer&) = delete;

 private:
  using Clock = std::chrono::steady_clock;
  double* total_;
  Clock::time_point start_;
};

}  // namespace hsf::menutrace
