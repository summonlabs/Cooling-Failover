// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).
// Runs the cases of one contract program. "--case <name>" runs that case alone.

#include <string>
#include <vector>

#include "test_framework.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

int main(int argc, char** argv) {
#if defined(_WIN32)
  ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
  std::string filter;
  if (argc == 3 && std::string(argv[1]) == "--case") {
    filter = std::string("--filter=.") + argv[2];
  }
  std::vector<char*> arguments{argv[0]};
  if (!filter.empty()) {
    arguments.push_back(filter.data());
  }
  return ::cf_test::Registry::instance().run(static_cast<int>(arguments.size()), arguments.data());
}
