// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// What a transition attempt reports, and what ends it.

#include "contract/world.hpp"

using namespace cf_contract;

CF_TEST(Transition, FencingAPlanFencesItsAttempt) {
  World world;
  KeepingRuntime runtime;
  runtime.silent = {EffectKind::FlowEstablished};
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.state, AttemptState::PartiallyObserved);
  CF_CHECK_OK(world.it().fence_plan(plan.id, FenceReason::RequestedByCaller, tick(2)));
  CF_ASSIGN_OR_FAIL(fenced, world.it().get_attempt(attempt.id));
  CF_CHECK_EQ(fenced.state, AttemptState::Fenced);
  CF_CHECK_OK(world.reopen());
  CF_ASSIGN_OR_FAIL(recovered, world.it().get_attempt(attempt.id));
  CF_CHECK_EQ(recovered.state, AttemptState::Fenced);
}

CF_TEST(Transition, AClosedPlanLeavesTheDomainFree) {
  World world;
  KeepingRuntime runtime;
  runtime.silent = {EffectKind::FlowEstablished};
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_OK(world.it().fence_plan(plan.id, FenceReason::RequestedByCaller, tick(2)));
  CF_CHECK_OK(world.it().verify_attempt(attempt.id));
  CF_CHECK(world.it().state().active_plan.is_nil());
  CF_CHECK_OK(world.plan(2, PlanKind::Failover, 1, 2));
}

CF_TEST(Transition, AnAnswerOfAnyLengthIsRecordedWithItsCommand) {
  World world;
  KeepingRuntime runtime;
  runtime.answer.detail = std::string(kMaxTextFieldBytes + 1, 'x');
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.state, AttemptState::Verified);
  CF_CHECK_EQ(runtime.issued, static_cast<std::uint32_t>(plan.commands.size()));
}

CF_TEST(Transition, AnUnknownOutcomeIsARejection) {
  World world;
  KeepingRuntime runtime;
  runtime.answer.outcome = static_cast<CommandOutcome>(99);
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.state, AttemptState::Failed);
  CF_CHECK_EQ(world.it().state().commands.size(), plan.commands.size());
  CF_CHECK_OK(world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(runtime.issued, static_cast<std::uint32_t>(plan.commands.size()));
}

CF_TEST(Transition, ACommandTheRuntimeKnewIsObserved) {
  // The runtime took the command before and says so. Its effects count the same.
  World world;
  KeepingRuntime runtime;
  runtime.answer.outcome = CommandOutcome::Replayed;
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.state, AttemptState::Verified);
}

CF_TEST(Transition, ACommandNotIssuedYetWasNotRefused) {
  World world;
  KeepingRuntime runtime;
  runtime.answer.outcome = CommandOutcome::Refused;
  world.port = &runtime;
  world.options.max_commands_per_execution = 1;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_CHECK_EQ(plan.commands.size(), std::size_t{2});
  CF_ASSIGN_OR_FAIL(first, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(first.commands_refused, 1U);
  CF_CHECK_EQ(first.state, AttemptState::RequestsIssued);
  CF_ASSIGN_OR_FAIL(second, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(second.id, first.id);
  CF_CHECK_EQ(second.state, AttemptState::Failed);
}

CF_TEST(Transition, AnObservationIdentityNamesOneGeneration) {
  World world;
  KeepingRuntime runtime;
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_CHECK_OK(world.move(1, PlanKind::Failover, 1, 2));
  EffectObservationRecord known = world.it().state().observations.begin()->second;
  CF_CHECK_OK(world.it().submit_observation(known));
  known.topology = TopologyGeneration::from_value(2);
  const auto answer = world.it().submit_observation(known);
  CF_CHECK_MSG(refused(answer, ErrorCode::DuplicateIdentity), text_of(answer));
}

CF_TEST(Transition, AnEffectSentAgainAfterARestartCounts) {
  World world;
  KeepingRuntime runtime;
  runtime.silent = {EffectKind::ReturnTemperatureInBand};
  world.port = &runtime;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(partial, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(partial.state, AttemptState::PartiallyObserved);
  CF_CHECK_OK(world.reopen());
  // The runtime keeps what it recorded and reports the last effect now.
  runtime.silent.clear();
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  CF_CHECK_EQ(attempt.id, partial.id);
  CF_CHECK_EQ(attempt.state, AttemptState::Verified);
}

CF_TEST(Transition, ARefusedRecordLeavesTheEvidenceCurrent) {
  World world;
  KeepingRuntime runtime;
  runtime.silent = {EffectKind::ReturnTemperatureInBand};
  world.port = &runtime;
  world.options.store.max_record_bytes = 4096;
  CF_CHECK_OK(world.install());
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  CF_ASSIGN_OR_FAIL(attempt, world.it().execute_plan(plan.id, world.now));
  TopologyProjection large = world.facility.topology(world.evidence(), world.now);
  large.stamp.reference = std::string(kMaxTextFieldBytes, 'r');
  CF_CHECK_ERROR(world.it().import_topology(large), ErrorCode::BoundsExceeded);
  CF_CHECK(!world.it().state().streaks.empty());
  CF_ASSIGN_OR_FAIL(after, world.it().get_attempt(attempt.id));
  CF_CHECK_EQ(after.state, AttemptState::PartiallyObserved);
}
