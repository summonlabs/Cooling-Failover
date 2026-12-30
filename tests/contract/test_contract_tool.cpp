// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// The administration tool.

#include "contract/run_program.hpp"
#include "contract/world.hpp"

using namespace cf_contract;

namespace {

struct Tool {
  Scratch scratch;

  [[nodiscard]] Finished run(const std::string& command, const std::vector<std::string>& more = {},
                             const std::string& root = "store") {
    std::vector<std::string> arguments = {command, "--root", scratch.file(root)};
    arguments.insert(arguments.end(), more.begin(), more.end());
    Program program(scratch, PROGRAM_CFCTL, arguments, Scratch::utf8(scratch.path()));
    return program.finish();
  }
  void ok(const std::string& command, const std::vector<std::string>& more = {}) {
    const Finished finished = run(command, more);
    CF_CHECK_MSG(finished.code == 0,
                 command + " ended with " + std::to_string(finished.code) + ": " + finished.err +
                     finished.out);
  }
};

}  // namespace

CF_TEST(Tool, OnlyInitCreatesAStore) {
  Tool tool;
  tool.ok("init");
  for (const char* command : {"status", "digest", "candidates", "checkpoint", "recover", "failover"}) {
    const Finished finished = tool.run(command, {}, "mistyped");
    CF_CHECK_MSG(finished.code == 8, std::string(command) + " ended with " +
                                         std::to_string(finished.code) + ": " + finished.err);
    CF_CHECK(!std::filesystem::exists(tool.scratch.path() / "mistyped"));
  }
}

CF_TEST(Tool, AnUnknownCommandTouchesNothing) {
  Tool tool;
  CF_CHECK_EQ(tool.run("statsu").code, 2);
  CF_CHECK(!std::filesystem::exists(tool.scratch.path() / "store"));
}

CF_TEST(Tool, ANumberIsTakenWhole) {
  Tool tool;
  tool.ok("init");
  const std::vector<std::vector<std::string>> mistyped = {
      {"--target", "2x"}, {"--incumbent", "one"}, {"--degrade", ""}, {"--heal", "-1"},
      {"--domain", "3699113985,"}};
  for (const std::vector<std::string>& option : mistyped) {
    const Finished finished = tool.run("failover", option);
    CF_CHECK_MSG(finished.code == 2, option[0] + " " + option[1] + " ended with " +
                                         std::to_string(finished.code) + ": " + finished.out);
  }
  const Finished status = tool.run("status", {"--json"});
  CF_CHECK_MSG(status.out.find("\"plans\":0") != std::string::npos, status.out);
}

CF_TEST(Tool, HealingAGroupLeavesTheOthersAsTheyAre) {
  Tool tool;
  tool.ok("init");
  tool.ok("candidates", {"--degrade", "1"});
  const Finished healed = tool.run("candidates", {"--heal", "2"});
  CF_CHECK_EQ(healed.code, 0);
  CF_CHECK_MSG(healed.out.find("HealthUnavailable") != std::string::npos, healed.out);
}

CF_TEST(Tool, ASecondFailoverIsANewOne) {
  Tool tool;
  tool.ok("init");
  tool.ok("failover", {"--incumbent", "1", "--degrade", "1"});
  tool.ok("failover", {"--incumbent", "2", "--target", "1", "--heal", "1"});
  tool.ok("failover", {"--incumbent", "1", "--degrade", "1"});
  const Finished status = tool.run("status", {"--json"});
  CF_CHECK_MSG(status.out.find("\"plans\":3") != std::string::npos, status.out);
}
