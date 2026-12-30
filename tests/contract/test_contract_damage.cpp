// Cooling Failover - contract cases.
//
// Part of the Data Center Control Plane (DCCP).

// A log that is damaged is not a log that was interrupted.

#include "contract/world.hpp"

using namespace cf_contract;

namespace {

// A store without a rollback guard, so that only the log itself can tell.
struct Damaged : World {
  std::string log;
  std::string bytes;
  std::vector<std::size_t> offsets;

  Damaged() {
    options.store.rollback_guard_every = 0;
    CF_CHECK_OK(install());
    owned.reset();
    log = Scratch::utf8(file("wal.log"));
    bytes = file_bytes(log);
    offsets = record_offsets(bytes);
    CF_CHECK(offsets.size() > 6);
  }
  [[nodiscard]] Result<void> open_with(const std::string& changed) {
    CF_CHECK(put_bytes(log, changed));
    return open();
  }
  [[nodiscard]] std::string flipped(std::size_t at) const {
    std::string changed = bytes;
    changed[at] = static_cast<char>(changed[at] ^ 0x5A);
    return changed;
  }
};

}  // namespace

CF_TEST(Damage, APayloadBeforeOtherRecordsIsCorrupt) {
  Damaged store;
  const auto answer = store.open_with(store.flipped(store.offsets[3] + 40));
  CF_CHECK_MSG(refused(answer, ErrorCode::StoreCorrupt), text_of(answer));
  // Nothing was cut off: the intact log still opens whole.
  CF_CHECK_EQ(file_bytes(store.log).size(), store.bytes.size());
}

CF_TEST(Damage, AHeaderBeforeOtherRecordsIsCorrupt) {
  Damaged store;
  const auto answer = store.open_with(store.flipped(store.offsets[3] + 5));
  CF_CHECK_MSG(refused(answer, ErrorCode::StoreCorrupt), text_of(answer));
}

CF_TEST(Damage, ALastRecordOfALaterVersionIsKept) {
  Damaged store;
  const std::vector<std::uint8_t> payload(8, 1U);
  const std::vector<std::uint8_t> later = RecordFrame::encode(
      static_cast<RecordType>(999),
      CommitSequence::from_value(static_cast<std::uint64_t>(store.offsets.size())), payload);
  const std::string longer = store.bytes + std::string(later.begin(), later.end());
  const auto answer = store.open_with(longer);
  CF_CHECK_MSG(refused(answer, ErrorCode::StoreVersionUnsupported), text_of(answer));
  CF_CHECK_EQ(file_bytes(store.log).size(), longer.size());
}

CF_TEST(Damage, AnEventOfALaterVersionIsNotSkipped) {
  // Two bytes of payload under the type 999.
  const std::vector<std::uint8_t> stream = {2, 0, 0, 0, 0xE7, 0x03, 1, 1};
  const auto answer = decode_event_stream(stream);
  CF_CHECK_MSG(refused(answer, ErrorCode::StoreVersionUnsupported), text_of(answer));
}

CF_TEST(Damage, AnInterruptedAppendIsStillCutOff) {
  Damaged store;
  const std::size_t last = store.offsets[store.offsets.size() - 2];
  CF_CHECK_OK(store.open_with(store.bytes.substr(0, last + 30)));
  CF_CHECK(store.it().recovery().discarded_torn_tail);
  CF_CHECK_EQ(store.it().state().last_commit.value(),
              static_cast<std::uint64_t>(store.offsets.size() - 2));
}
