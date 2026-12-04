#include "sampler.h"

// clang-format off
#include <winsock2.h>
#include <ws2ipdef.h>
#include <winternl.h>
#include <winioctl.h>
#include <d3dkmthk.h>
#include <iphlpapi.h>
#include <netioapi.h>
// clang-format on

#include <algorithm>

#include "../../shared/log.h"

namespace vitrail::monitor {
namespace {

uint64_t FileTimeValue(const FILETIME& ft) {
  return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

uint64_t NowTicks100ns() {
  FILETIME ft;
  GetSystemTimePreciseAsFileTime(&ft);
  return FileTimeValue(ft);
}

// --- GPU -------------------------------------------------------------------------------------------

struct GpuAdapter {
  LUID luid{};
  std::vector<int64_t> lastRunning;  // per node, 100 ns units
};

std::vector<GpuAdapter> OpenGpuAdapters() {
  std::vector<GpuAdapter> result;
  D3DKMT_ENUMADAPTERS2 enumArgs{};
  if (D3DKMTEnumAdapters2(&enumArgs) != 0 || enumArgs.NumAdapters == 0) return result;
  std::vector<D3DKMT_ADAPTERINFO> infos(enumArgs.NumAdapters);
  enumArgs.pAdapters = infos.data();
  if (D3DKMTEnumAdapters2(&enumArgs) != 0) return result;
  for (ULONG i = 0; i < enumArgs.NumAdapters; ++i) {
    const auto& info = infos[i];
    D3DKMT_ADAPTERTYPE type{};
    D3DKMT_QUERYADAPTERINFO query{};
    query.hAdapter = info.hAdapter;
    query.Type = KMTQAITYPE_ADAPTERTYPE;
    query.pPrivateDriverData = &type;
    query.PrivateDriverDataSize = sizeof(type);
    const bool typeKnown = D3DKMTQueryAdapterInfo(&query) == 0;
    D3DKMT_CLOSEADAPTER close{};
    close.hAdapter = info.hAdapter;
    D3DKMTCloseAdapter(&close);
    // Skip the software rasterizer (Microsoft Basic Render Driver) and display-only adapters.
    if (typeKnown && (type.SoftwareDevice || !type.RenderSupported)) continue;

    D3DKMT_QUERYSTATISTICS stats{};
    stats.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    stats.AdapterLuid = info.AdapterLuid;
    if (D3DKMTQueryStatistics(&stats) != 0) continue;
    GpuAdapter adapter;
    adapter.luid = info.AdapterLuid;
    adapter.lastRunning.assign(stats.QueryResult.AdapterInformation.NodeCount, -1);
    result.push_back(std::move(adapter));
  }
  return result;
}

// Busiest engine across all GPUs, in percent, over `elapsed100ns`. -1 when nothing could be read.
float SampleGpu(std::vector<GpuAdapter>& adapters, uint64_t elapsed100ns) {
  float busiest = -1;
  for (auto& adapter : adapters) {
    for (size_t node = 0; node < adapter.lastRunning.size(); ++node) {
      D3DKMT_QUERYSTATISTICS stats{};
      stats.Type = D3DKMT_QUERYSTATISTICS_NODE;
      stats.AdapterLuid = adapter.luid;
      stats.QueryNode.NodeId = static_cast<UINT>(node);
      if (D3DKMTQueryStatistics(&stats) != 0) continue;
      const int64_t running = stats.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
      const int64_t last = adapter.lastRunning[node];
      adapter.lastRunning[node] = running;
      if (last < 0 || elapsed100ns == 0) continue;
      const float pct = 100.0f * static_cast<float>(running - last) / static_cast<float>(elapsed100ns);
      busiest = std::max(busiest, std::clamp(pct, 0.0f, 100.0f));
    }
  }
  return busiest;
}

// --- Disk ------------------------------------------------------------------------------------------

struct Disk {
  HANDLE handle = INVALID_HANDLE_VALUE;
  DISK_PERFORMANCE last{};
  bool primed = false;
};

std::vector<Disk> OpenDisks() {
  std::vector<Disk> disks;
  for (int i = 0; i < 32; ++i) {
    wchar_t path[32];
    swprintf_s(path, L"\\\\.\\PhysicalDrive%d", i);
    // No access rights are needed for IOCTL_DISK_PERFORMANCE, so this works without admin.
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    DISK_PERFORMANCE perf{};
    DWORD bytes = 0;
    if (!DeviceIoControl(h, IOCTL_DISK_PERFORMANCE, nullptr, 0, &perf, sizeof(perf), &bytes, nullptr)) {
      CloseHandle(h);
      continue;
    }
    Disk disk;
    disk.handle = h;
    disk.last = perf;
    disk.primed = true;
    disks.push_back(disk);
  }
  return disks;
}

void SampleDisks(std::vector<Disk>& disks, float& active, double& read, double& write, double seconds) {
  active = disks.empty() ? -1.0f : 0.0f;
  read = write = 0;
  for (auto& disk : disks) {
    DISK_PERFORMANCE perf{};
    DWORD bytes = 0;
    if (!DeviceIoControl(disk.handle, IOCTL_DISK_PERFORMANCE, nullptr, 0, &perf, sizeof(perf), &bytes, nullptr)) {
      continue;
    }
    const double query = static_cast<double>(perf.QueryTime.QuadPart - disk.last.QueryTime.QuadPart);
    const double idle = static_cast<double>(perf.IdleTime.QuadPart - disk.last.IdleTime.QuadPart);
    if (disk.primed && query > 0) {
      active = std::max(active, static_cast<float>(std::clamp(100.0 * (1.0 - idle / query), 0.0, 100.0)));
      if (seconds > 0) {
        read += static_cast<double>(perf.BytesRead.QuadPart - disk.last.BytesRead.QuadPart) / seconds;
        write += static_cast<double>(perf.BytesWritten.QuadPart - disk.last.BytesWritten.QuadPart) / seconds;
      }
    }
    disk.last = perf;
    disk.primed = true;
  }
}

// --- Network ---------------------------------------------------------------------------------------

bool NetworkTotals(uint64_t& in, uint64_t& out) {
  in = out = 0;
  MIB_IF_TABLE2* table = nullptr;
  if (GetIfTable2(&table) != NO_ERROR || !table) return false;
  for (ULONG i = 0; i < table->NumEntries; ++i) {
    const MIB_IF_ROW2& row = table->Table[i];
    // Physical adapters only, so traffic through virtual switches and VPNs is not counted twice.
    if (!row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
    if (row.OperStatus != IfOperStatusUp || row.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    in += row.InOctets;
    out += row.OutOctets;
  }
  FreeMibTable(table);
  return true;
}

}  // namespace

struct Sampler::State {
  uint64_t lastTime = 0;
  uint64_t lastIdle = 0, lastKernel = 0, lastUser = 0;
  uint64_t lastIn = 0, lastOut = 0;
  bool netPrimed = false;
  std::vector<GpuAdapter> gpus;
  std::vector<Disk> disks;
  int tick = 0;

  ~State() {
    for (auto& d : disks) CloseHandle(d.handle);
  }
};

Sampler::Sampler(HWND notify, UINT message) : notify_(notify), message_(message) {
  state_ = new State();
  state_->gpus = OpenGpuAdapters();
  state_->disks = OpenDisks();
  Log(L"System monitor: %zu GPU(s), %zu disk(s).", state_->gpus.size(), state_->disks.size());
  Tick();  // primes the counters; the first real sample comes one second later

  timer_ = CreateThreadpoolTimer(OnTimer, this, nullptr);
  if (timer_) {
    ULARGE_INTEGER due{};
    due.QuadPart = static_cast<ULONGLONG>(-10'000'000LL);  // 1 s from now (relative)
    FILETIME ft{due.LowPart, due.HighPart};
    // 1 s period; a 100 ms window lets Windows coalesce the wakeup with other timers.
    SetThreadpoolTimer(timer_, &ft, 1000, 100);
  }
}

Sampler::~Sampler() {
  if (timer_) {
    SetThreadpoolTimer(timer_, nullptr, 0, 0);
    WaitForThreadpoolTimerCallbacks(timer_, TRUE);
    CloseThreadpoolTimer(timer_);
  }
  delete state_;
}

VOID CALLBACK Sampler::OnTimer(PTP_CALLBACK_INSTANCE, PVOID context, PTP_TIMER) {
  auto* self = static_cast<Sampler*>(context);
  if (InterlockedCompareExchange(&self->busy_, 1, 0) != 0) return;  // previous tick still running
  self->Tick();
  InterlockedExchange(&self->busy_, 0);
}

void Sampler::Tick() {
  State& s = *state_;
  const uint64_t now = NowTicks100ns();
  const uint64_t elapsed = s.lastTime ? now - s.lastTime : 0;
  const double seconds = static_cast<double>(elapsed) / 1e7;
  Sample sample;

  FILETIME idleFt, kernelFt, userFt;
  if (GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
    const uint64_t idle = FileTimeValue(idleFt), kernel = FileTimeValue(kernelFt), user = FileTimeValue(userFt);
    const uint64_t total = (kernel - s.lastKernel) + (user - s.lastUser);  // kernel time includes idle
    if (s.lastTime && total > 0) {
      sample.cpu = std::clamp(100.0f * (1.0f - static_cast<float>(idle - s.lastIdle) / static_cast<float>(total)),
                              0.0f, 100.0f);
    }
    s.lastIdle = idle;
    s.lastKernel = kernel;
    s.lastUser = user;
  }

  MEMORYSTATUSEX mem{};
  mem.dwLength = sizeof(mem);
  if (GlobalMemoryStatusEx(&mem)) {
    sample.ramTotal = mem.ullTotalPhys;
    sample.ramUsed = mem.ullTotalPhys - mem.ullAvailPhys;
    sample.ram = mem.ullTotalPhys ? 100.0f * static_cast<float>(sample.ramUsed) / static_cast<float>(mem.ullTotalPhys) : 0;
  }

  sample.gpu = SampleGpu(s.gpus, elapsed);
  SampleDisks(s.disks, sample.disk, sample.diskRead, sample.diskWrite, seconds);

  uint64_t in = 0, out = 0;
  if (NetworkTotals(in, out)) {
    // Counters can go backwards when an adapter disappears; treat that as zero traffic.
    if (s.netPrimed && seconds > 0) {
      sample.netDown = in >= s.lastIn ? static_cast<double>(in - s.lastIn) / seconds : 0;
      sample.netUp = out >= s.lastOut ? static_cast<double>(out - s.lastOut) / seconds : 0;
    }
    s.lastIn = in;
    s.lastOut = out;
    s.netPrimed = true;
  }

  const bool first = s.lastTime == 0;
  s.lastTime = now;
  if (first) return;

  AcquireSRWLockExclusive(&lock_);
  ring_[next_] = sample;
  next_ = (next_ + 1) % kHistoryLength;
  count_ = std::min(count_ + 1, kHistoryLength);
  ReleaseSRWLockExclusive(&lock_);
  if (notify_) PostMessageW(notify_, message_, 0, 0);
}

bool Sampler::Latest(Sample& out) const {
  AcquireSRWLockShared(&lock_);
  const bool any = count_ > 0;
  if (any) out = ring_[(next_ + kHistoryLength - 1) % kHistoryLength];
  ReleaseSRWLockShared(&lock_);
  return any;
}

History Sampler::Snapshot() const {
  History h;
  AcquireSRWLockShared(&lock_);
  h.samples.reserve(count_);
  const size_t start = (next_ + kHistoryLength - count_) % kHistoryLength;
  for (size_t i = 0; i < count_; ++i) h.samples.push_back(ring_[(start + i) % kHistoryLength]);
  ReleaseSRWLockShared(&lock_);
  return h;
}

}  // namespace vitrail::monitor
