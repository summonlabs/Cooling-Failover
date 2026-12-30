// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// A commit that is reported as failed is not in the store.

#include "contract/world.hpp"

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace cf_contract;

namespace {

// Takes the right to read away from the log an orchestrator has open, so that the
// record is written and its read-back fails.
class Unreadable {
 public:
  explicit Unreadable(int descriptor) : descriptor_(descriptor), kept_(::_dup(descriptor)) {
    HANDLE writable = nullptr;
    const HANDLE self = ::GetCurrentProcess();
    CF_CHECK(::DuplicateHandle(self, reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor)), self,
                               &writable, FILE_GENERIC_WRITE, FALSE, 0) != 0);
    const int narrowed =
        ::_open_osfhandle(reinterpret_cast<std::intptr_t>(writable), _O_BINARY | _O_WRONLY);
    CF_CHECK(narrowed >= 0 && ::_dup2(narrowed, descriptor) == 0);
    ::_close(narrowed);
  }
  ~Unreadable() {
    ::_dup2(kept_, descriptor_);
    ::_close(kept_);
  }
  Unreadable(const Unreadable&) = delete;
  Unreadable& operator=(const Unreadable&) = delete;

 private:
  int descriptor_;
  int kept_;
};

// The descriptor the next opened file gets, which is that of the log: it is the
// only file an open store keeps open through the C library.
int next_descriptor() {
  const int descriptor = ::_open("NUL", _O_RDONLY);
  ::_close(descriptor);
  return descriptor;
}

}  // namespace

CF_TEST(Commit, AFailedCommitDoesNotReturnAfterARestart) {
  World world;
  const int log = next_descriptor();
  CF_CHECK_OK(world.install());
  const std::uint64_t commit = world.it().state().last_commit.value();
  world.now = tick(5);
  {
    const Unreadable unreadable(log);
    CF_CHECK(!world.health(1, HealthState::Unavailable).has_value());
  }
  CF_CHECK_EQ(world.it().state().last_commit.value(), commit);
  CF_CHECK_OK(world.reopen());
  CF_CHECK_EQ(world.it().state().last_commit.value(), commit);
  CF_CHECK_EQ(world.it().state().health.at(source(1)).state, HealthState::Healthy);
}

CF_TEST(Commit, ACommitAfterAFailedOneIsKept) {
  World world;
  const int log = next_descriptor();
  CF_CHECK_OK(world.install());
  const std::uint64_t commit = world.it().state().last_commit.value();
  world.now = tick(5);
  {
    const Unreadable unreadable(log);
    CF_CHECK(!world.it().import_topology(world.facility.topology(world.evidence(), world.now))
                  .has_value());
  }
  // The next record is shorter than the one that failed.
  const auto next = world.health(1, HealthState::Degraded);
  CF_CHECK_MSG(next.has_value(), text_of(next));
  CF_CHECK_OK(world.reopen());
  CF_CHECK(!world.it().recovery().discarded_torn_tail);
  CF_CHECK_EQ(world.it().state().last_commit.value(), commit + 1);
  CF_CHECK_EQ(world.it().state().health.at(source(1)).state, HealthState::Degraded);
}
#endif
