// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// The bounds of what is kept, and what a store that reached them still does.

#include "contract/world.hpp"

using namespace cf_contract;

namespace {

// Closes one plan after the other, up to \p count.
void close_plans(World& world, std::uint64_t count) {
  for (std::uint64_t request = 1; request <= count; ++request) {
    CF_ASSIGN_OR_FAIL(plan, world.plan(request, PlanKind::Failover, 1, 2));
    CF_CHECK_OK(world.it().fence_plan(plan.id, FenceReason::RequestedByCaller, world.now));
  }
}

}  // namespace

CF_TEST(Retention, AStoreOpensAfterAnyNumberOfPlans) {
  World world;
  world.options.store.flush_on_commit = false;
  CF_CHECK_OK(world.install());
  close_plans(world, kMaxRetainedPlans + 5);
  CF_CHECK(world.it().state().plans.size() <= kMaxRetainedPlans);
  const Digest before = world.it().state_digest();
  const auto opened = world.reopen();
  CF_CHECK_MSG(opened.has_value(), text_of(opened));
  CF_CHECK_EQ(world.it().state_digest(), before);
  CF_CHECK_OK(world.plan(9000, PlanKind::Failover, 1, 2));
}

CF_TEST(Retention, AStoreOpensAfterAnyNumberOfAttempts) {
  // The runtime cannot be reached, and somebody keeps trying.
  World world;
  world.options.store.flush_on_commit = false;
  synthetic::SyntheticRuntimeBehaviour offline;
  offline.reachable = false;
  world.liquid.set_behaviour(offline);
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  for (std::uint32_t round = 0; round < kMaxRetainedAttempts + 5; ++round) {
    CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
    CF_CHECK_EQ(attempt.state, AttemptState::Failed);
  }
  const auto opened = world.reopen();
  CF_CHECK_MSG(opened.has_value(), text_of(opened));
  // The attempt that issued the commands is still there to answer for them.
  const CommandRecord& command = world.it().state().commands.begin()->second;
  CF_CHECK_OK(world.it().get_attempt(command.attempt));
}

CF_TEST(Retention, TheRequestOfARetiredPlanIsNotANewOne) {
  World world;
  world.options.store.flush_on_commit = false;
  CF_CHECK_OK(world.install());
  close_plans(world, kMaxRetainedPlans + 5);
  const auto late = world.plan(1, PlanKind::Failover, 1, 2);
  CF_CHECK_MSG(refused(late, ErrorCode::PlanNotFound), text_of(late));
  CF_CHECK_OK(world.it().checkpoint());
  CF_CHECK_OK(world.reopen());
  const auto later = world.plan(1, PlanKind::Failover, 1, 2);
  CF_CHECK_MSG(refused(later, ErrorCode::PlanNotFound), text_of(later));
}

CF_TEST(Retention, TheConfiguredNumberOfObservationsIsKept) {
  World world;
  world.options.max_retained_observations = 4;
  KeepingRuntime runtime;
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.state, AttemptState::Verified);
  EffectObservationRecord record = world.it().state().observations.begin()->second;
  for (std::uint64_t number = 1; number <= 6; ++number) {
    record.id = ObservationId::from_value(9000 + number);
    record.sequence = EffectSequence::from_value(9000 + number);
    CF_CHECK_OK(world.it().submit_observation(record));
  }
  CF_CHECK_EQ(world.it().state().observations.size(), std::size_t{4});
  CF_CHECK(world.it().state().observations.count(ObservationId::from_value(9006)) == 1);
  CF_CHECK_OK(world.reopen());
  CF_CHECK_EQ(world.it().state().observations.size(), std::size_t{4});
}
