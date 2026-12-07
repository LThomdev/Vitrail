#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "../../shared/common.h"

namespace vitrail::monitor {

// One reading of the whole system, taken once a second.
struct Sample {
  float cpu = 0;           // percent of all logical processors
  float ram = 0;           // percent of physical memory in use
  uint64_t ramUsed = 0;    // bytes
  uint64_t ramTotal = 0;   // bytes
  float gpu = -1;          // percent, busiest engine of the busiest GPU; -1 = not available
  double netDown = 0;      // bytes per second, physical network adapters
  double netUp = 0;
  float disk = -1;         // percent active time of the busiest physical disk; -1 = not available
  double diskRead = 0;     // bytes per second, all physical disks
  double diskWrite = 0;
};

inline constexpr size_t kHistoryLength = 60;

// The last kHistoryLength samples, oldest first.
struct History {
  std::vector<Sample> samples;
};

// Samples CPU, memory, GPU, network and disk once a second on a thread-pool timer and posts `message`
// to `notify` after each sample, while someone is looking (SetNotify). Uses only cheap, documented calls:
// GetSystemTimes, GlobalMemoryStatusEx, D3DKMTQueryStatistics (the counters Task Manager uses for GPU
// engines), GetIfEntry2 and IOCTL_DISK_PERFORMANCE. No admin rights needed.
class Sampler {
 public:
  Sampler(HWND notify, UINT message);
  ~Sampler();
  Sampler(const Sampler&) = delete;
  Sampler& operator=(const Sampler&) = delete;

  // Whether to post `message`. Sampling goes on either way: the panel shows the last minute.
  void SetNotify(bool on) { InterlockedExchange(&wanted_, on ? 1 : 0); }
  // Devices were added or removed: looks for GPUs and disks again with the next sample.
  void DevicesChanged() { InterlockedExchange(&rescan_, 1); }

  bool Latest(Sample& out) const;
  History Snapshot() const;

 private:
  struct State;
  static VOID CALLBACK OnTimer(PTP_CALLBACK_INSTANCE, PVOID context, PTP_TIMER);
  void Tick();

  HWND notify_;
  UINT message_;
  PTP_TIMER timer_ = nullptr;
  State* state_ = nullptr;  // only touched by Tick (one at a time)
  volatile LONG busy_ = 0;
  volatile LONG wanted_ = 1;
  volatile LONG rescan_ = 0;

  mutable SRWLOCK lock_ = SRWLOCK_INIT;
  std::array<Sample, kHistoryLength> ring_{};
  size_t count_ = 0;
  size_t next_ = 0;
};

}  // namespace vitrail::monitor
