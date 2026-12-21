#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "mc/core/hints.hpp"
#include "mc/core/state_machine.hpp"

namespace mc {

// Fixed-size records in a circular log on raw NOR flash. Every record is
// 16 bytes: sequence (u32), unix time (u32, 0 when the clock is not set),
// 7 payload bytes and a CRC-8 over the first 15 bytes. Erased flash (all
// 0xFF) is empty. Sectors are erased just before the head enters them, so
// the oldest sector is dropped as a whole.
inline constexpr std::size_t kRecordSize = 16;
inline constexpr std::size_t kFlashSectorSize = 4096;
inline constexpr std::size_t kRecordsPerSector = kFlashSectorSize / kRecordSize;
inline constexpr std::uint32_t kInvalidSequence = 0xFFFFFFFFU;

using RecordBytes = std::array<std::uint8_t, kRecordSize>;

// Storage with NOR semantics: write() only clears bits, erase_sector() sets
// a whole sector back to 0xFF.
class FlashStorage {
  public:
    virtual ~FlashStorage() = default;
    virtual std::size_t size() const = 0;
    virtual bool read(std::size_t offset, std::uint8_t* data,
                      std::size_t length) = 0;
    virtual bool write(std::size_t offset, const std::uint8_t* data,
                       std::size_t length) = 0;
    virtual bool erase_sector(std::size_t sector) = 0;
};

std::uint8_t crc8(const std::uint8_t* data, std::size_t size) noexcept;

class RecordLog {
  public:
    explicit RecordLog(FlashStorage& storage) noexcept : storage_(storage) {}

    // Finds the newest valid record. A torn or partly written slot after it
    // is skipped, never overwritten. Needs at least two sectors.
    bool mount();
    // Fills in the sequence and CRC and writes the record at the head.
    bool append(RecordBytes& record);

    std::uint32_t next_sequence() const noexcept { return next_sequence_; }
    std::size_t capacity() const noexcept { return slots_; }

    // Visits valid records from newest to oldest until visit() returns false
    // or max_records were visited. Returns how many were visited.
    using Visitor = bool (*)(const RecordBytes& record, void* context);
    std::size_t read_latest(std::size_t max_records, Visitor visit,
                            void* context);

  private:
    bool read_slot(std::size_t slot, RecordBytes& record);
    bool prepare_head();

    FlashStorage& storage_;
    std::size_t slots_ = 0;
    std::size_t head_ = 0;
    std::uint32_t next_sequence_ = 0;
    bool mounted_ = false;
};

bool record_valid(const RecordBytes& record) noexcept;
std::uint32_t record_sequence(const RecordBytes& record) noexcept;
std::uint32_t record_time(const RecordBytes& record) noexcept;

// One record per minute for the history chart.
struct HistoryEntry {
    std::uint32_t sequence = 0;
    std::uint32_t unix_time = 0;
    MachineState state = MachineState::Off;
    bool alarm = false;
    bool learning = false;
    float ewma = 0.0F;          // stored as D * 100, saturated at 655.35
    float delta_t_c = 0.0F;     // stored as centi-degrees
    std::uint8_t top_feature = kNoFeature;
};

RecordBytes encode_history(const HistoryEntry& entry) noexcept;
bool decode_history(const RecordBytes& record, HistoryEntry& entry) noexcept;

enum class EventType : std::uint8_t {
    Boot = 1,
    AlarmRaised = 2,
    AlarmCleared = 3,
    LearnStarted = 4,
    LearnDone = 5,
    LearnFailed = 6,
};

const char* to_string(EventType type) noexcept;

// Events are delivered to Telegram/MQTT later, so they are logged first.
struct EventEntry {
    std::uint32_t sequence = 0;
    std::uint32_t unix_time = 0;
    EventType type = EventType::Boot;
    MachineState state = MachineState::Off;
    std::uint8_t top_feature = kNoFeature;
    float ewma = 0.0F;   // D * 100
    float top_z = 0.0F;  // z * 10, saturated at +/-3276.7
};

RecordBytes encode_event(const EventEntry& entry) noexcept;
bool decode_event(const RecordBytes& record, EventEntry& entry) noexcept;

}  // namespace mc
