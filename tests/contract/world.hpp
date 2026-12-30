// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

#ifndef COOLING_FAILOVER_TESTS_CONTRACT_WORLD_HPP
#define COOLING_FAILOVER_TESTS_CONTRACT_WORLD_HPP

// An orchestrator over a store of its own and the synthetic plant, with a clock
// the case sets.

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "contract/scratch.hpp"
#include "cooling_failover/orchestrator.hpp"
#include "cooling_failover/synthetic.hpp"
#include "test_framework.hpp"

namespace cf_contract {

using namespace cooling_failover;

template <class T>
[[nodiscard]] bool refused(const Result<T>& result, ErrorCode code) {
  return !result.has_value() && result.status().code() == code;
}

template <class T>
[[nodiscard]] std::string text_of(const Result<T>& result) {
  return result.has_value() ? std::string("accepted") : result.status().canonical_line();
}

[[nodiscard]] inline SourceGroupId group(std::uint64_t value) { return SourceGroupId::from_value(value); }
[[nodiscard]] inline CoolingSourceId source(std::uint64_t value) {
  return CoolingSourceId::from_value(value);
}
[[nodiscard]] inline Tick tick(std::uint64_t value) { return Tick::from_value(value); }

[[nodiscard]] inline synthetic::SyntheticSpec plant() {
  return synthetic::two_group_plant(FailoverDomainId::from_value(245));
}

// The plant of a case that wants recovery to be judged by the streak alone.
[[nodiscard]] inline synthetic::SyntheticSpec quick_plant() {
  synthetic::SyntheticSpec spec = plant();
  spec.policy.recovery_consecutive_healthy = 1;
  spec.policy.recovery_dwell_ticks = 0;
  spec.policy.max_transitions_per_window = 0;
  return spec;
}

struct World {
  Scratch scratch;
  OrchestratorOptions options;
  synthetic::SyntheticFacility facility;
  synthetic::SyntheticControlRuntime airflow{OwnerSystem::AirflowControl, "airflow"};
  synthetic::SyntheticControlRuntime liquid{OwnerSystem::LiquidCoolingControl, "liquid"};
  ControlRuntimePort* port = nullptr;  // takes the place of both when set
  std::unique_ptr<CoolingFailoverOrchestrator> owned;
  Tick now = tick(1);
  std::uint64_t evidence_id = 1000;

  explicit World(synthetic::SyntheticSpec spec = plant()) : facility(std::move(spec)) {
    options.store.root = scratch.path() / "store";
  }

  [[nodiscard]] CoolingFailoverOrchestrator& it() { return *owned; }
  [[nodiscard]] EvidenceId evidence() { return EvidenceId::from_value(++evidence_id); }

  [[nodiscard]] Result<void> open() {
    CF_TRY_ASSIGN(opened, CoolingFailoverOrchestrator::open(options, facility.domain()));
    owned = std::move(opened);
    attach();
    return Result<void>();
  }
  void attach() {
    owned->set_control_runtime(OwnerSystem::AirflowControl, port != nullptr ? port : &airflow);
    owned->set_control_runtime(OwnerSystem::LiquidCoolingControl, port != nullptr ? port : &liquid);
  }
  [[nodiscard]] Result<void> reopen() {
    owned.reset();
    return open();
  }

  [[nodiscard]] Result<void> health(std::uint64_t id, HealthState state) {
    facility.set_health(source(id), state);
    CF_TRY(owned->record_health(facility.health_for(source(id), evidence(), now)));
    return Result<void>();
  }
  [[nodiscard]] Result<void> capacity() {
    CF_TRY(owned->record_capacity(facility.capacity(evidence(), now)));
    return Result<void>();
  }
  [[nodiscard]] Result<void> authority(AuthorityState state, std::uint64_t epoch) {
    facility.set_authority(state, ControlPlaneEpoch::from_value(epoch));
    CF_TRY(owned->record_authority(facility.authority(evidence(), now)));
    return Result<void>();
  }

  // Everything a plan needs, observed now.
  [[nodiscard]] Result<void> install() { return install(facility.topology(evidence(), now)); }
  [[nodiscard]] Result<void> install(const TopologyProjection& topology) {
    CF_TRY(open());
    CF_TRY(owned->register_domain(now));
    CF_TRY(owned->import_topology(topology));
    CF_TRY(capacity());
    CF_TRY(owned->install_policy(facility.spec().policy));
    CF_TRY(owned->install_obligations(facility.obligations(evidence(), now)));
    CF_TRY(authority(AuthorityState::Granted, 1));
    for (const SourceDescriptor& described : topology.sources) {
      CF_TRY(health(described.source.value(), HealthState::Healthy));
    }
    CF_TRY(owned->establish_epoch(ControlPlaneEpoch::from_value(1), now));
    return Result<void>();
  }

  [[nodiscard]] Result<FailoverPlan> plan(std::uint64_t request, PlanKind kind,
                                          std::uint64_t incumbent, std::uint64_t target = 0) {
    PlanRequest wanted;
    wanted.request = RequestId::from_value(request);
    wanted.now = now;
    wanted.kind = kind;
    wanted.incumbent = group(incumbent);
    wanted.target = group(target);
    wanted.reason = "contract case";
    return owned->create_plan(wanted);
  }
  // Makes a plan and carries it out; the attempt must verify.
  [[nodiscard]] Result<FailoverPlan> move(std::uint64_t request, PlanKind kind,
                                          std::uint64_t incumbent, std::uint64_t target) {
    CF_TRY_ASSIGN(made, plan(request, kind, incumbent, target));
    CF_TRY_ASSIGN(attempt, owned->execute_plan(made.id, now));
    if (attempt.state != AttemptState::Verified) {
      return Status::error(ErrorCode::PartialTransition, to_string(attempt.state));
    }
    return owned->get_plan(made.id);
  }

  [[nodiscard]] std::filesystem::path file(const char* name) const {
    return domain_store_directory(options.store.root, facility.domain()) / name;
  }
};

// The topology of a plant whose group \p of has a second source, number 3.
[[nodiscard]] inline TopologyProjection with_second_source(const World& world, EvidenceId evidence,
                                                           std::uint64_t of) {
  TopologyProjection topology = world.facility.topology(evidence, world.now);
  SourceDescriptor second = topology.sources.front();
  second.source = source(3);
  second.group = group(of);
  topology.sources.push_back(second);
  return topology;
}

// A control runtime that answers as the case says and keeps its observations: a
// second question gets the same records again.
class KeepingRuntime : public ControlRuntimePort {
 public:
  ControlResponse answer{};
  std::vector<EffectKind> silent{};
  std::uint32_t issued = 0;

  [[nodiscard]] const char* name() const noexcept override { return "keeping"; }
  [[nodiscard]] Result<ControlResponse> issue(const ControlRequest&) override {
    ++issued;
    return answer;
  }
  [[nodiscard]] Result<std::vector<EffectObservationRecord>> poll_effects(
      const ControlRequest& request) override {
    std::vector<EffectObservationRecord> found;
    for (EffectKind effect : request.requested_effects) {
      if (std::find(silent.begin(), silent.end(), effect) != silent.end()) {
        continue;
      }
      const std::uint64_t number = 100U * (request.step + 1U) + static_cast<std::uint64_t>(effect);
      EffectObservationRecord record;
      record.id = ObservationId::from_value(number);
      record.command = request.command;
      record.group = request.target;
      record.effect = effect;
      record.origin = ObservationOrigin::LiquidCoolingControl;
      record.sequence = EffectSequence::from_value(1000 + number);
      record.topology = TopologyGeneration::from_value(1);
      record.capacity = CapacityGeneration::from_value(1);
      record.epoch = request.epoch;
      record.observed_at = request.issued_at;
      found.push_back(record);
    }
    return found;
  }
};

// The offsets of the records in a write-ahead log, and its end.
[[nodiscard]] inline std::vector<std::size_t> record_offsets(const std::string& log) {
  std::vector<std::size_t> offsets;
  const std::vector<std::uint8_t> bytes(log.begin(), log.end());
  std::size_t at = 32;
  while (at < bytes.size()) {
    const auto frame = RecordFrame::decode(std::span<const std::uint8_t>(bytes).subspan(at));
    if (!frame.has_value()) {
      break;
    }
    offsets.push_back(at);
    at += frame->frame_bytes;
  }
  offsets.push_back(at);
  return offsets;
}

}  // namespace cf_contract

#endif  // COOLING_FAILOVER_TESTS_CONTRACT_WORLD_HPP
