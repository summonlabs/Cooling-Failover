// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// What an arrangement is judged on.

#include <algorithm>

#include "contract/world.hpp"

using namespace cf_contract;

namespace {

// The evidence of a plant, all observed at \p at, without a store.
DomainState state_of(const synthetic::SyntheticFacility& facility, Tick at,
                     std::uint64_t max_age = 0) {
  DomainState state;
  state.domain = facility.domain();
  state.registered = true;
  state.epoch = ControlPlaneEpoch::from_value(1);
  state.epoch_established = true;
  state.has_topology = state.has_capacity = state.has_policy = true;
  state.has_obligations = state.has_authority = true;
  state.topology = facility.topology(EvidenceId::from_value(1), at);
  state.capacity = facility.capacity(EvidenceId::from_value(2), at);
  state.policy = facility.spec().policy;
  state.policy.stamp.observed_at = at;
  state.policy.max_evidence_age_ticks = max_age;
  state.obligations = facility.obligations(EvidenceId::from_value(3), at);
  state.authority = facility.authority(EvidenceId::from_value(4), at);
  for (const SourceDescriptor& described : state.topology.sources) {
    state.health[described.source] = facility.health_for(
        described.source, EvidenceId::from_value(10 + described.source.value()), at);
  }
  return state;
}

FailoverCandidate judge(const DomainState& state, std::uint64_t of, Tick now) {
  CandidateKey key;
  key.groups.push_back(group(of));
  CF_ASSIGN_OR_FAIL(candidate, evaluate_arrangement(state, key, now));
  return candidate;
}

bool has(const FailoverCandidate& candidate, EligibilityCause cause) {
  return std::find(candidate.causes.begin(), candidate.causes.end(), cause) !=
         candidate.causes.end();
}

void add_source(DomainState& state, std::uint64_t id, std::uint64_t of) {
  SourceDescriptor second = state.topology.sources.front();
  second.source = source(id);
  second.group = group(of);
  state.topology.sources.push_back(second);
}

}  // namespace

CF_TEST(Eligibility, AMemberWithoutEvidenceIsNotCoveredByItsNeighbour) {
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(5));
  CF_CHECK(judge(state, 2, tick(5)).is_eligible());
  add_source(state, 3, 2);
  const FailoverCandidate candidate = judge(state, 2, tick(5));
  CF_CHECK_EQ(candidate.state, EligibilityState::Indeterminate);
  CF_CHECK(has(candidate, EligibilityCause::HealthMissing));
}

CF_TEST(Eligibility, AMemberWithOldEvidenceIsNotCurrent) {
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(500), 100);
  add_source(state, 3, 2);
  SourceHealthEvidence old = state.health.at(source(2));
  old.source = source(3);
  old.stamp.observed_at = tick(450);
  state.health[source(3)] = old;
  CF_CHECK(judge(state, 2, tick(500)).is_eligible());
  state.health[source(3)].stamp.observed_at = tick(399);
  const FailoverCandidate candidate = judge(state, 2, tick(500));
  CF_CHECK_EQ(candidate.state, EligibilityState::Ineligible);
  CF_CHECK(has(candidate, EligibilityCause::EvidenceTooOld));
}

CF_TEST(Eligibility, OldObligationsAreNotCurrent) {
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(500), 100);
  state.obligations.stamp.observed_at = tick(399);
  CF_CHECK(has(judge(state, 2, tick(500)), EligibilityCause::EvidenceTooOld));
  state.obligations.stamp.observed_at = tick(501);
  const FailoverCandidate candidate = judge(state, 2, tick(500));
  CF_CHECK(has(candidate, EligibilityCause::EvidenceFromFuture));
  CF_CHECK(!candidate.is_eligible());
}

CF_TEST(Eligibility, ABlockIsCurrentByItsOwnObservation) {
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(500), 100);
  for (BlockAvailability& block : state.capacity.blocks) {
    block.observed_at = tick(399);
  }
  const FailoverCandidate old = judge(state, 2, tick(500));
  CF_CHECK(!old.is_eligible());
  CF_CHECK(has(old, EligibilityCause::CapacityEvidenceStale));
  CF_CHECK(old.usable_capacity.is_zero());
  for (BlockAvailability& block : state.capacity.blocks) {
    block.observed_at = tick(501);
  }
  const FailoverCandidate future = judge(state, 2, tick(500));
  CF_CHECK_EQ(future.state, EligibilityState::Indeterminate);
  CF_CHECK(has(future, EligibilityCause::EvidenceFromFuture));
}

CF_TEST(Eligibility, ABlockOwnerReportedFromTheFutureIsUndecided) {
  // The shared block of group 1 belongs to a source of group 2.
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(5));
  state.health[source(2)].stamp.observed_at = tick(6);
  const FailoverCandidate candidate = judge(state, 1, tick(5));
  CF_CHECK_EQ(candidate.state, EligibilityState::Indeterminate);
  CF_CHECK_EQ(candidate.usable_capacity, Watts::from_watts(400000));
}

CF_TEST(Eligibility, OwnerGroupFirstPrefersOwnedBlocks) {
  // Both blocks belong to group 2 and serve group 1 as well: each arrangement
  // allocates both, and only group 2 owns them.
  synthetic::SyntheticSpec spec = plant();
  spec.policy.rank_order = {RankCriterion::OwnerGroupFirst};
  spec.policy.headroom_margin = BasisPoints::zero();
  spec.groups[0].owns_blocks.clear();
  spec.groups[1].owns_blocks = {ReserveBlockId::from_value(1), ReserveBlockId::from_value(2)};
  spec.blocks.resize(2);
  for (synthetic::SyntheticBlock& block : spec.blocks) {
    block.nominal = Watts::from_watts(200000);
    block.serving_groups = {group(1), group(2)};
  }
  const synthetic::SyntheticFacility facility(spec);
  const DomainState state = state_of(facility, tick(5));
  std::vector<FailoverCandidate> candidates = {judge(state, 1, tick(5)), judge(state, 2, tick(5))};
  CF_CHECK(candidates[0].is_eligible() && candidates[1].is_eligible());
  CF_CHECK_EQ(candidates[0].allocations.size(), candidates[1].allocations.size());
  CF_CHECK_OK(rank_candidates(candidates, state.policy));
  CF_CHECK_EQ(candidates[1].rank, 0U);
  CF_CHECK_EQ(candidates[0].rank, 1U);
}

CF_TEST(Eligibility, ACandidateNamesTheEvidenceItWasJudgedOn) {
  const synthetic::SyntheticFacility facility(plant());
  DomainState state = state_of(facility, tick(5));
  const FailoverCandidate first = judge(state, 2, tick(5));
  CF_CHECK(!first.evidence_digest.is_zero());
  state.health[source(2)].stamp.evidence = EvidenceId::from_value(99);
  CF_CHECK(first.evidence_digest != judge(state, 2, tick(5)).evidence_digest);
}
