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

// From the performance counter: the clock on the wall can be set forwards or back between two samples.
uint64_t NowTicks100ns() {
  static const uint64_t frequency = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return static_cast<uint64_t>(f.QuadPart);
  }();
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const uint64_t ticks = static_cast<uint64_t>(now.QuadPart);
  return ticks / frequency * 10'000'000 + ticks % frequency * 10'000'000 / frequency;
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

// Finds the GPUs again, keeping the counters of those that were there before.
void RefreshGpuAdapters(std::vector<GpuAdapter>& adapters) {
  auto fresh = OpenGpuAdapters();
  for (auto& now : fresh) {
    for (auto& before : adapters) {
      if (before.luid.LowPart == now.luid.LowPart && before.luid.HighPart == now.luid.HighPart &&
          before.lastRunning.size() == now.lastRunning.size()) {
        now.lastRunning = std::move(before.lastRunning);
        break;
      }
    }
  }
  adapters = std::move(fresh);
}

// Busiest engine across all GPUs, in percent, over `elapsed100ns`. -1 when nothing could be read.
// lost: a GPU no longer answers (its driver was restarted or updated, which gives it a new identity).
float SampleGpu(std::vector<GpuAdapter>& adapters, uint64_t elapsed100ns, bool& lost) {
  float busiest = -1;
  for (auto& adapter : adapters) {
    bool answered = adapter.lastRunning.empty();
    for (size_t node = 0; node < adapter.lastRunning.size(); ++node) {
      D3DKMT_QUERYSTATISTICS stats{};
      stats.Type = D3DKMT_QUERYSTATISTICS_NODE;
      stats.AdapterLuid = adapter.luid;
      stats.QueryNode.NodeId = static_cast<UINT>(node);
      if (D3DKMTQueryStatistics(&stats) != 0) continue;
      answered = true;
      const int64_t running = stats.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
      const int64_t last = adapter.lastRunning[node];
      adapter.lastRunning[node] = running;
      if (last < 0 || elapsed100ns == 0) continue;
      const float pct = 100.0f * static_cast<float>(running - last) / static_cast<float>(elapsed100ns);
      busiest = std::max(busiest, std::clamp(pct, 0.0f, 100.0f));
    }
    if (!answered) lost = true;
  }
  return busiest;
}

// --- Disk ------------------------------------------------------------------------------------------

struct Disk {
  int number = 0;                        // PhysicalDrive<number>
  HANDLE handle = INVALID_HANDLE_VALUE;  // kept open, except for disks that can be unplugged
  DISK_PERFORMANCE last{};
};

// No access rights are needed for IOCTL_DISK_PERFORMANCE, so this works without admin.
HANDLE OpenDisk(int number) {
  wchar_t path[32];
  swprintf_s(path, L"\\\\.\\PhysicalDrive%d", number);
  return CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
}

bool ReadDisk(HANDLE disk, DISK_PERFORMANCE& perf) {
  DWORD bytes = 0;
  return DeviceIoControl(disk, IOCTL_DISK_PERFORMANCE, nullptr, 0, &perf, sizeof(perf), &bytes, nullptr) != FALSE;
}

bool CanBeUnplugged(HANDLE disk) {
  STORAGE_HOTPLUG_INFO info{};
  DWORD bytes = 0;
  return DeviceIoControl(disk, IOCTL_STORAGE_GET_HOTPLUG_INFO, nullptr, 0, &info, sizeof(info), &bytes, nullptr) &&
         (info.DeviceHotplug || info.MediaRemovable || info.MediaHotplug);
}

void CloseDisks(std::vector<Disk>& disks) {
  for (auto& disk : disks) {
    if (disk.handle != INVALID_HANDLE_VALUE) CloseHandle(disk.handle);
  }
  disks.clear();
}

// Finds the disks (again), keeping the counters of those that were there before.
void RefreshDisks(std::vector<Disk>& disks) {
  std::vector<Disk> fresh;
  for (int i = 0; i < 32; ++i) {
    HANDLE h = OpenDisk(i);
    if (h == INVALID_HANDLE_VALUE) continue;
    Disk disk;
    disk.number = i;
    if (!ReadDisk(h, disk.last)) {
      CloseHandle(h);
      continue;
    }
    for (const auto& before : disks) {
      if (before.number == i) disk.last = before.last;
    }
    // An open handle could be in the way of "Safely remove", so those are opened for each reading.
    if (CanBeUnplugged(h)) CloseHandle(h);
    else disk.handle = h;
    fresh.push_back(disk);
  }
  CloseDisks(disks);
  disks = std::move(fresh);
}

// lost: a disk no longer answers.
void SampleDisks(std::vector<Disk>& disks, float& active, double& read, double& write, double seconds, bool& lost) {
  active = disks.empty() ? -1.0f : 0.0f;
  read = write = 0;
  for (auto& disk : disks) {
    const bool kept = disk.handle != INVALID_HANDLE_VALUE;
    HANDLE h = kept ? disk.handle : OpenDisk(disk.number);
    DISK_PERFORMANCE perf{};
    const bool ok = h != INVALID_HANDLE_VALUE && ReadDisk(h, perf);
    if (!kept && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) {
      lost = true;
      continue;
    }
    const double query = static_cast<double>(perf.QueryTime.QuadPart - disk.last.QueryTime.QuadPart);
    const double idle = static_cast<double>(perf.IdleTime.QuadPart - disk.last.IdleTime.QuadPart);
    const double bytesRead = static_cast<double>(perf.BytesRead.QuadPart - disk.last.BytesRead.QuadPart);
    const double bytesWritten = static_cast<double>(perf.BytesWritten.QuadPart - disk.last.BytesWritten.QuadPart);
    disk.last = perf;
    // Counters that went backwards belong to another disk that got this number.
    if (query <= 0 || idle < 0 || bytesRead < 0 || bytesWritten < 0) continue;
    active = std::max(active, static_cast<float>(std::clamp(100.0 * (1.0 - idle / query), 0.0, 100.0)));
    if (seconds > 0) {
      read += bytesRead / seconds;
      write += bytesWritten / seconds;
    }
  }
}

// --- Network ---------------------------------------------------------------------------------------

// Windows lists dozens of interfaces (43 on a plain laptop), nearly all of them filters and tunnels, and
// listing them takes ten times as long as everything else here. So the list is read only when Windows
// reports a change, and once a minute in case it didn't. In between, only the adapters in use are read.
constexpr int kNetworkRescanTicks = 60;

struct NetAdapter {
  ULONG64 luid = 0;
  uint64_t in = 0, out = 0;  // bytes since it came up, as of the last sample
};

void RefreshNetwork(std::vector<NetAdapter>& adapters) {
  MIB_IF_TABLE2* table = nullptr;
  if (GetIfTable2(&table) != NO_ERROR || !table) return;
  std::vector<NetAdapter> fresh;
  for (ULONG i = 0; i < table->NumEntries; ++i) {
    const MIB_IF_ROW2& row = table->Table[i];
    // Physical adapters only, so traffic through virtual switches and VPNs is not counted twice.
    if (!row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
    if (row.OperStatus != IfOperStatusUp || row.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
    // A new one starts at its current count: what it carried before is not this second's traffic.
    NetAdapter adapter{row.InterfaceLuid.Value, row.InOctets, row.OutOctets};
    for (const auto& before : adapters) {
      if (before.luid == adapter.luid) adapter = before;
    }
    fresh.push_back(adapter);
  }
  FreeMibTable(table);
  adapters = std::move(fresh);
}

// Bytes since the last sample. lost: an adapter went away or down.
void SampleNetwork(std::vector<NetAdapter>& adapters, uint64_t& in, uint64_t& out, bool& lost) {
  in = out = 0;
  for (auto& adapter : adapters) {
    MIB_IF_ROW2 row{};
    row.InterfaceLuid.Value = adapter.luid;
    if (GetIfEntry2(&row) != NO_ERROR || row.OperStatus != IfOperStatusUp) {
      lost = true;
      continue;
    }
    // Some drivers start counting again from 0 after a reconnect.
    if (row.InOctets >= adapter.in) in += row.InOctets - adapter.in;
    if (row.OutOctets >= adapter.out) out += row.OutOctets - adapter.out;
    adapter.in = row.InOctets;
    adapter.out = row.OutOctets;
  }
}

VOID NETIOAPI_API_ OnInterfaceChange(PVOID context, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) {
  InterlockedExchange(static_cast<volatile LONG*>(context), 1);
}

}  // namespace

struct Sampler::State {
  uint64_t lastTime = 0;
  uint64_t lastIdle = 0, lastKernel = 0, lastUser = 0;
  std::vector<GpuAdapter> gpus;
  std::vector<Disk> disks;
  std::vector<NetAdapter> network;
  volatile LONG networkChanged = 0;
  HANDLE networkNotify = nullptr;
  int networkAge = 0;    // samples since the interfaces were last listed
  int deviceAge = 0;     // samples since the GPUs and disks were last looked for

  ~State() {
    if (networkNotify) CancelMibChangeNotify2(networkNotify);
    CloseDisks(disks);
  }
};

Sampler::Sampler(HWND notify, UINT message) : notify_(notify), message_(message) {
  state_ = new State();
  state_->gpus = OpenGpuAdapters();
  RefreshDisks(state_->disks);
  NotifyIpInterfaceChange(AF_UNSPEC, OnInterfaceChange, const_cast<LONG*>(&state_->networkChanged), FALSE,
                          &state_->networkNotify);
  RefreshNetwork(state_->network);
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

  ++s.deviceAge;
  if (InterlockedExchange(&rescan_, 0) != 0) {
    s.deviceAge = 0;
    const size_t gpus = s.gpus.size(), disks = s.disks.size();
    RefreshGpuAdapters(s.gpus);
    RefreshDisks(s.disks);
    if (s.gpus.size() != gpus || s.disks.size() != disks) {
      Log(L"System monitor: now %zu GPU(s), %zu disk(s).", s.gpus.size(), s.disks.size());
    }
  }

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

  bool deviceLost = false;
  sample.gpu = SampleGpu(s.gpus, elapsed, deviceLost);
  SampleDisks(s.disks, sample.disk, sample.diskRead, sample.diskWrite, seconds, deviceLost);
  if (deviceLost && s.deviceAge >= 10) DevicesChanged();  // look again, but not every second

  if (InterlockedExchange(&s.networkChanged, 0) != 0 || ++s.networkAge >= kNetworkRescanTicks) {
    s.networkAge = 0;
    RefreshNetwork(s.network);
  }
  uint64_t in = 0, out = 0;
  bool adapterLost = false;
  SampleNetwork(s.network, in, out, adapterLost);
  if (adapterLost) InterlockedExchange(&s.networkChanged, 1);
  if (seconds > 0) {
    sample.netDown = static_cast<double>(in) / seconds;
    sample.netUp = static_cast<double>(out) / seconds;
  }

  const bool first = s.lastTime == 0;
  s.lastTime = now;
  if (first) return;

  AcquireSRWLockExclusive(&lock_);
  ring_[next_] = sample;
  next_ = (next_ + 1) % kHistoryLength;
  count_ = std::min(count_ + 1, kHistoryLength);
  ReleaseSRWLockExclusive(&lock_);
  if (notify_ && wanted_) PostMessageW(notify_, message_, 0, 0);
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
