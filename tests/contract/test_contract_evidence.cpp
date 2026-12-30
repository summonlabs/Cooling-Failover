// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// What imported evidence may say, and when.

#include "contract/world.hpp"

using namespace cf_contract;

CF_TEST(Evidence, AnIdentityNamesOneTopology) {
  World world;
  const TopologyProjection topology = world.facility.topology(world.evidence(), world.now);
  CF_CHECK_OK(world.install(topology));
  CF_CHECK_OK(world.it().import_topology(topology));  // the same again
  TopologyProjection other = topology;
  other.groups.back().designated_primary = true;
  const auto answer = world.it().import_topology(other);
  CF_CHECK_MSG(refused(answer, ErrorCode::DuplicateIdentity), text_of(answer));
}

CF_TEST(Evidence, AnIdentityNamesOnePolicy) {
  World world;
  CF_CHECK_OK(world.install());
  RedundancyPolicy other = world.facility.spec().policy;
  CF_CHECK_OK(world.it().install_policy(other));
  other.minimum_independent_groups = 2;
  const auto answer = world.it().install_policy(other);
  CF_CHECK_MSG(refused(answer, ErrorCode::DuplicateIdentity), text_of(answer));
}

CF_TEST(Evidence, AnIdentityNamesOneCapacitySnapshot) {
  // The digest a plan is bound to names the snapshot by identity and time: other
  // content under the same name would change the ground under a running plan.
  World world;
  CF_CHECK_OK(world.install());
  CapacityAvailabilityEvidence snapshot = world.facility.capacity(world.evidence(), world.now);
  CF_CHECK_OK(world.it().record_capacity(snapshot));
  CF_ASSIGN_OR_FAIL(plan, world.plan(1, PlanKind::Failover, 1, 2));
  snapshot.blocks.back().state = AvailabilityState::Zero;
  snapshot.blocks.back().available = Watts::zero();
  const auto answer = world.it().record_capacity(snapshot);
  CF_CHECK_MSG(refused(answer, ErrorCode::DuplicateIdentity), text_of(answer));
  CF_CHECK_EQ(world.it().state().plans.at(plan.id).state, PlanState::Active);
}

CF_TEST(Evidence, AnIdentityNamesOneObligationSet) {
  World world;
  CF_CHECK_OK(world.install());
  ObligationSet set = world.it().state().obligations;
  set.obligations.front().required_capacity = Watts::from_watts(1);
  const auto answer = world.it().install_obligations(set);
  CF_CHECK_MSG(refused(answer, ErrorCode::DuplicateIdentity), text_of(answer));
}

CF_TEST(Evidence, AnOlderSnapshotOfAGenerationIsReordered) {
  World world;
  world.now = tick(10);
  CF_CHECK_OK(world.install());
  const auto capacity = world.it().record_capacity(world.facility.capacity(world.evidence(), tick(9)));
  CF_CHECK_MSG(refused(capacity, ErrorCode::EvidenceReordered), text_of(capacity));
  const auto topology = world.it().import_topology(world.facility.topology(world.evidence(), tick(9)));
  CF_CHECK_MSG(refused(topology, ErrorCode::EvidenceReordered), text_of(topology));
  const auto obligations =
      world.it().install_obligations(world.facility.obligations(world.evidence(), tick(9)));
  CF_CHECK_MSG(refused(obligations, ErrorCode::EvidenceReordered), text_of(obligations));
}

CF_TEST(Evidence, ALateGrantOfAnOlderEpochIsSuperseded) {
  World world;
  CF_CHECK_OK(world.install());
  world.now = tick(5);
  CF_CHECK_OK(world.authority(AuthorityState::Granted, 3));
  world.now = tick(6);
  const auto answer = world.authority(AuthorityState::Granted, 2);
  CF_CHECK_MSG(refused(answer, ErrorCode::SupersededEpoch), text_of(answer));
  CF_CHECK_EQ(world.it().state().authority.epoch.value(), std::uint64_t{3});
}

CF_TEST(Evidence, AnAcknowledgementIsNoPhysicalEvidence) {
  World world;
  CF_CHECK_OK(world.install());
  world.now = tick(5);
  for (OwnerSystem owner : {OwnerSystem::ActuationControllerAck, OwnerSystem::CoolingFailover}) {
    SourceHealthEvidence health = world.facility.health_for(source(2), world.evidence(), world.now);
    health.stamp.owner = owner;
    const auto first = world.it().record_health(health);
    CF_CHECK_MSG(refused(first, ErrorCode::EvidenceOwnerMismatch), text_of(first));
    CapacityAvailabilityEvidence capacity = world.facility.capacity(world.evidence(), world.now);
    capacity.stamp.owner = owner;
    const auto second = world.it().record_capacity(capacity);
    CF_CHECK_MSG(refused(second, ErrorCode::EvidenceOwnerMismatch), text_of(second));
  }
}

CF_TEST(Evidence, OneObservationCountsOnce) {
  World world;
  CF_CHECK_OK(world.install());
  world.now = tick(5);
  const SourceHealthEvidence health =
      world.facility.health_for(source(1), world.evidence(), world.now);
  CF_CHECK_OK(world.it().record_health(health));
  const std::uint32_t counted = world.it().state().streaks.at(group(1)).consecutive_healthy;
  const std::uint64_t commit = world.it().state().last_commit.value();
  for (int again = 0; again < 5; ++again) {
    CF_CHECK_OK(world.it().record_health(health));
  }
  CF_CHECK_EQ(world.it().state().streaks.at(group(1)).consecutive_healthy, counted);
  CF_CHECK_EQ(world.it().state().last_commit.value(), commit);
}

CF_TEST(Evidence, LogicalTimeNeverGoesBack) {
  World world;
  CF_CHECK_OK(world.install());
  world.now = tick(50);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  world.now = tick(10);
  CF_CHECK_OK(world.health(2, HealthState::Healthy));
  CF_CHECK_EQ(world.it().state().last_tick, tick(50));
}
