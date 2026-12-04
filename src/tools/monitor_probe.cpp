// Development tool: prints the system monitor's samples once a second, to compare them with Task
// Manager or Windows performance counters.   monitor_probe.exe [seconds]
#include <cstdio>
#include <cstdlib>

#include "../host/monitor/sampler.h"

int wmain(int argc, wchar_t** argv) {
  const int seconds = argc > 1 ? _wtoi(argv[1]) : 10;
  vitrail::monitor::Sampler sampler(nullptr, 0);
  for (int i = 0; i < seconds; ++i) {
    Sleep(1000);
    vitrail::monitor::Sample s;
    if (!sampler.Latest(s)) continue;
    wprintf(L"cpu %5.1f%%  ram %5.1f%% (%.1f/%.1f GB)  gpu %5.1f%%  net down %8.0f up %8.0f B/s  "
            L"disk %5.1f%% read %9.0f write %9.0f B/s\n",
            s.cpu, s.ram, s.ramUsed / 1073741824.0, s.ramTotal / 1073741824.0, s.gpu, s.netDown, s.netUp, s.disk,
            s.diskRead, s.diskWrite);
  }
  return 0;
}
