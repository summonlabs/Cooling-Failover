// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// When service may return to the primary arrangement, and when it may move while
// it holds.

#include "contract/world.hpp"

using namespace cf_contract;

namespace {

// Service rests on group 2 afterwards, and the primary is healthy again.
void rest_on_the_alternate(World& world, std::uint64_t request) {
  CF_CHECK_OK(world.health(1, HealthState::Unavailable));
  CF_CHECK_OK(world.move(request, PlanKind::Failover, 1, 2));
}

}  // namespace

CF_TEST(Recovery, TheIncumbentIsTheTargetOfTheLatestCompletedPlan) {
  World world(quick_plant());
  CF_CHECK_OK(world.install());
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  world.now = tick(20);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  CF_CHECK_OK(world.move(2, PlanKind::ReturnToPrimary, 2, 1));
  world.now = tick(30);
  rest_on_the_alternate(world, 3);
  world.now = tick(40);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  CF_ASSIGN_OR_FAIL(decision, world.it().evaluate_recovery(world.now));
  CF_CHECK_EQ(decision.incumbent, group(2));
  CF_CHECK_MSG(decision.eligible, decision.detail);
}

CF_TEST(Recovery, AGroupIsHealthyWhenAllOfItIs) {
  synthetic::SyntheticSpec spec = quick_plant();
  spec.policy.recovery_consecutive_healthy = 2;
  World world(spec);
  CF_CHECK_OK(world.install(with_second_source(world, world.evidence(), 1)));
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  // One round of evidence: each of the two sources was seen healthy once.
  world.now = tick(20);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  CF_CHECK_OK(world.health(3, HealthState::Healthy));
  CF_ASSIGN_OR_FAIL(once, world.it().evaluate_recovery(world.now));
  CF_CHECK_EQ(once.consecutive_healthy, 1U);
  CF_CHECK(!once.eligible);
  world.now = tick(21);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  CF_CHECK_OK(world.health(3, HealthState::Healthy));
  CF_ASSIGN_OR_FAIL(twice, world.it().evaluate_recovery(world.now));
  CF_CHECK_EQ(twice.consecutive_healthy, 2U);
  CF_CHECK_MSG(twice.eligible, twice.detail);
}

CF_TEST(Recovery, AStreakOfAnOlderGenerationDoesNotCount) {
  World world(quick_plant());
  CF_CHECK_OK(world.install());
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  world.now = tick(20);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  world.facility.set_capacity_generation(CapacityGeneration::from_value(2));
  CF_CHECK_OK(world.capacity());
  CF_ASSIGN_OR_FAIL(before, world.it().evaluate_recovery(world.now));
  CF_CHECK(!before.eligible);
  CF_CHECK_EQ(before.consecutive_healthy, 0U);
  world.now = tick(21);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  CF_ASSIGN_OR_FAIL(after, world.it().evaluate_recovery(world.now));
  CF_CHECK_MSG(after.eligible, after.detail);
}

CF_TEST(Recovery, AReturnToPrimaryWaitsForHysteresis) {
  World world;  // three healthy observations and a dwell of 30 ticks
  CF_CHECK_OK(world.install());
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  world.now = tick(20);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  const auto early = world.plan(2, PlanKind::ReturnToPrimary, 2);
  CF_CHECK_MSG(refused(early, ErrorCode::HysteresisNotSatisfied), text_of(early));
  for (std::uint64_t at : {21U, 22U}) {
    world.now = tick(at);
    CF_CHECK_OK(world.health(1, HealthState::Healthy));
  }
  const auto undwelled = world.plan(2, PlanKind::ReturnToPrimary, 2);
  CF_CHECK_MSG(refused(undwelled, ErrorCode::HysteresisNotSatisfied), text_of(undwelled));
  world.now = tick(50);
  CF_CHECK_OK(world.plan(2, PlanKind::ReturnToPrimary, 2));
}

CF_TEST(Recovery, ARebalanceNeedsAHealthyStreakToo) {
  World world;
  CF_CHECK_OK(world.install());
  const auto early = world.plan(1, PlanKind::Rebalance, 1, 2);
  CF_CHECK_MSG(refused(early, ErrorCode::HysteresisNotSatisfied), text_of(early));
  for (std::uint64_t at : {31U, 32U, 33U}) {
    world.now = tick(at);
    CF_CHECK_OK(world.health(2, HealthState::Healthy));
  }
  CF_CHECK_OK(world.plan(1, PlanKind::Rebalance, 1, 2));
}

CF_TEST(Recovery, TheOscillationGuardHoldsForThePlan) {
  synthetic::SyntheticSpec spec = quick_plant();
  spec.policy.max_transitions_per_window = 1;
  spec.policy.oscillation_window_ticks = 1000;
  World world(spec);
  CF_CHECK_OK(world.install());
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  world.now = tick(20);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  const auto answer = world.plan(2, PlanKind::ReturnToPrimary, 2);
  CF_CHECK_MSG(refused(answer, ErrorCode::OscillationGuard), text_of(answer));
}

CF_TEST(Recovery, AReturnToPrimaryTargetsThePrimary) {
  World world(quick_plant());
  CF_CHECK_OK(world.install());
  const auto answer = world.plan(1, PlanKind::ReturnToPrimary, 1, 2);
  CF_CHECK_MSG(refused(answer, ErrorCode::InvalidArgument), text_of(answer));
}

CF_TEST(Recovery, ACrashAfterTheCompletionKeepsTheTransition) {
  World world(quick_plant());
  world.options.store.rollback_guard_every = 0;
  CF_CHECK_OK(world.install());
  world.now = tick(10);
  rest_on_the_alternate(world, 1);
  CF_CHECK_EQ(world.it().state().transitions.size(), std::size_t{1});
  world.owned.reset();
  // The process died between the completion and the record of the transition.
  const std::string log = Scratch::utf8(world.file("wal.log"));
  const std::string bytes = file_bytes(log);
  const std::vector<std::size_t> offsets = record_offsets(bytes);
  CF_CHECK(offsets.size() > 3);
  const auto last = RecordFrame::decode(std::vector<std::uint8_t>(
      bytes.begin() + static_cast<std::ptrdiff_t>(offsets[offsets.size() - 2]), bytes.end()));
  CF_CHECK(last.has_value() && last->type == RecordType::TransitionRecorded);
  CF_CHECK(put_bytes(log, bytes.substr(0, offsets[offsets.size() - 2])));
  CF_CHECK_OK(world.open());
  CF_CHECK_EQ(world.it().state().transitions.size(), std::size_t{1});
  CF_CHECK_EQ(world.it().state().transitions.front().to_group, group(2));
}
