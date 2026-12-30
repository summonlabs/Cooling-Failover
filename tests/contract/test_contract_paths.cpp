// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// Where a store may be.

#include <cstdlib>

#include "contract/world.hpp"

using namespace cf_contract;

CF_TEST(Paths, ARootMayHaveAnyName) {
  // Letters no narrow code page holds together.
  World world;
  world.options.store.root = world.scratch.path() / L"\u65e5\u672c-\u03a9-\u0416";
  CF_CHECK_OK(world.install());
  CF_CHECK_OK(world.it().checkpoint());
  CF_CHECK_OK(world.reopen());
  CF_CHECK(world.it().state().registered);
}

#if defined(_WIN32)
CF_TEST(Paths, ALinkToNowhereIsALink) {
  const Scratch scratch;
  const std::filesystem::path target = scratch.path() / "target";
  const std::filesystem::path link = scratch.path() / "link";
  std::filesystem::create_directories(target);
  const std::string command = "cmd /c mklink /J \"" + Scratch::utf8(link) + "\" \"" +
                              Scratch::utf8(target) + "\" >nul 2>&1";
  CF_CHECK_EQ(std::system(command.c_str()), 0);
  std::filesystem::remove(target);
  for (const std::filesystem::path& root : {link, link / "store"}) {
    const auto answer = prepare_store_root(root);
    CF_CHECK_MSG(refused(answer, ErrorCode::PathReparsePoint), text_of(answer));
  }
  CF_CHECK(!std::filesystem::exists(target));
}
#endif
