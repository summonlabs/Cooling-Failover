// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// What a store and its snapshots hold.

#include <fstream>

#include "contract/world.hpp"

using namespace cf_contract;

namespace {

StoreOptions options_in(const Scratch& scratch) {
  StoreOptions options;
  options.root = scratch.path() / "store";
  return options;
}

}  // namespace

CF_TEST(Store, TheLargestRecordSurvivesARestart) {
  const Scratch scratch;
  const StoreOptions options = options_in(scratch);
  const std::vector<std::uint8_t> payload(options.max_record_bytes, 0x5AU);
  {
    CF_ASSIGN_OR_FAIL(store, DurableStore::open(options, FailoverDomainId::from_value(7)));
    CF_CHECK_OK(store->append(RecordType::DomainRegistered, payload));
  }
  const auto opened = DurableStore::open(options, FailoverDomainId::from_value(7));
  CF_CHECK_MSG(opened.has_value(), text_of(opened));
  CF_CHECK_EQ((*opened)->records().size(), std::size_t{1});
  CF_CHECK((*opened)->records().front().second == payload);
}

CF_TEST(Store, TheIdentityIsTheSameAtEveryOpen) {
  const Scratch scratch;
  Digest first;
  {
    CF_ASSIGN_OR_FAIL(store, DurableStore::open(options_in(scratch), FailoverDomainId::from_value(7)));
    CF_CHECK(store->recovery().created);
    first = store->store_identity();
  }
  CF_ASSIGN_OR_FAIL(again, DurableStore::open(options_in(scratch), FailoverDomainId::from_value(7)));
  CF_CHECK_EQ(again->store_identity(), first);
}

CF_TEST(Store, ASnapshotMayBeLargerThanOneRecord) {
  // The bound is the bound of one record. A state that outgrew it could never be
  // compacted again.
  World world;
  world.options.store.max_record_bytes = 1024;
  CF_CHECK_OK(world.install());
  CF_CHECK_OK(world.move(1, PlanKind::Failover, 1, 2));
  const auto published = world.it().checkpoint();
  CF_CHECK_MSG(published.has_value(), text_of(published));
  const std::uint64_t commit = world.it().state().last_commit.value();
  CF_CHECK_OK(world.reopen());
  CF_CHECK(world.it().recovery().snapshot_loaded);
  CF_CHECK_EQ(world.it().state().last_commit.value(), commit);
  CF_CHECK_EQ(world.it().state().plans.size(), std::size_t{1});
}

CF_TEST(Store, ACheckpointChangesNoCounter) {
  World world;
  CF_CHECK_OK(world.install());
  for (std::uint64_t at = 10; at < 30; ++at) {
    world.now = tick(at);
    CF_CHECK_OK(world.health(1, HealthState::Healthy));
  }
  const EvidenceSetGeneration generation = world.it().state().evidence_generation;
  const Digest digest = world.it().state_digest();
  CF_CHECK_OK(world.it().checkpoint());
  CF_CHECK_OK(world.reopen());
  CF_CHECK_EQ(world.it().state().evidence_generation.value(), generation.value());
  CF_CHECK_EQ(world.it().state().last_tick, tick(29));
  CF_CHECK_EQ(world.it().state_digest(), digest);
}

CF_TEST(Store, APublishedCheckpointIsNotAFailedOneForItsGuard) {
  World world;
  CF_CHECK_OK(world.install());
  {
    std::ifstream reader(world.file("rollback.guard"), std::ios::binary);
    CF_CHECK(static_cast<bool>(reader));
    const auto published = world.it().checkpoint();
    CF_CHECK_MSG(published.has_value(), text_of(published));
  }
  // The guard that was owed comes with the next commit.
  world.now = tick(5);
  CF_CHECK_OK(world.health(1, HealthState::Healthy));
  const std::uint64_t commit = world.it().state().last_commit.value();
  world.owned.reset();
  CF_ASSIGN_OR_FAIL(store, DurableStore::open(world.options.store, world.facility.domain()));
  CF_ASSIGN_OR_FAIL(guard, store->read_rollback_guard());
  CF_CHECK_EQ(guard.value(), commit);
}

CF_TEST(Store, ALargeStateHasADigestOfItsOwn) {
  DomainState state;
  state.domain = FailoverDomainId::from_value(7);
  for (std::uint64_t number = 1; number <= kMaxRetainedPlans + 8; ++number) {
    FailoverPlan plan;
    plan.id = PlanId::from_value(number);
    plan.reason = std::string(kMaxTextFieldBytes, 'a');
    state.plans[plan.id] = plan;
  }
  const std::vector<std::uint8_t> before = encode_state_canonical(state);
  state.plans.rbegin()->second.reason.back() = 'b';
  CF_CHECK(before != encode_state_canonical(state));
}
