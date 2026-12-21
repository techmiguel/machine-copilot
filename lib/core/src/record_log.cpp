#include "mc/core/record_log.hpp"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {

void put_u32(std::uint8_t* data, std::uint32_t value) noexcept {
    for (std::size_t index = 0; index < 4; ++index) {
        data[index] = static_cast<std::uint8_t>(value >> (index * 8));
    }
}

std::uint32_t get_u32(const std::uint8_t* data) noexcept {
    return static_cast<std::uint32_t>(data[0]) |
           static_cast<std::uint32_t>(data[1]) << 8 |
           static_cast<std::uint32_t>(data[2]) << 16 |
           static_cast<std::uint32_t>(data[3]) << 24;
}

void put_u16(std::uint8_t* data, std::uint16_t value) noexcept {
    data[0] = static_cast<std::uint8_t>(value);
    data[1] = static_cast<std::uint8_t>(value >> 8);
}

std::uint16_t get_u16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>(data[0] | data[1] << 8);
}

std::uint16_t to_centi_unsigned(float value) noexcept {
    if (std::isnan(value) || value <= 0.0F) {
        return 0U;
    }
    const float scaled = std::round(value * 100.0F);  // +inf saturates below
    return scaled >= 65535.0F ? 0xFFFFU : static_cast<std::uint16_t>(scaled);
}

std::int16_t to_scaled_signed(float value, float scale) noexcept {
    if (std::isnan(value)) {
        return 0;
    }
    const float scaled = std::round(value * scale);
    return static_cast<std::int16_t>(
        std::clamp(scaled, -32767.0F, 32767.0F));
}

bool all_erased(const RecordBytes& record) noexcept {
    return std::all_of(record.begin(), record.end(),
                       [](std::uint8_t byte) { return byte == 0xFF; });
}

bool valid_state(std::uint8_t value) noexcept {
    return value <= static_cast<std::uint8_t>(MachineState::Working);
}

}  // namespace

std::uint8_t crc8(const std::uint8_t* data, std::size_t size) noexcept {
    // CRC-8/SMBUS, polynomial 0x07.
    std::uint8_t crc = 0;
    for (std::size_t index = 0; index < size; ++index) {
        crc ^= data[index];
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<std::uint8_t>(
                (crc & 0x80U) != 0U ? (crc << 1) ^ 0x07U : crc << 1);
        }
    }
    return crc;
}

bool record_valid(const RecordBytes& record) noexcept {
    return !all_erased(record) &&
           record_sequence(record) != kInvalidSequence &&
           crc8(record.data(), kRecordSize - 1) == record[kRecordSize - 1];
}

std::uint32_t record_sequence(const RecordBytes& record) noexcept {
    return get_u32(record.data());
}

std::uint32_t record_time(const RecordBytes& record) noexcept {
    return get_u32(record.data() + 4);
}

bool RecordLog::read_slot(std::size_t slot, RecordBytes& record) {
    return storage_.read(slot * kRecordSize, record.data(), kRecordSize);
}

bool RecordLog::mount() {
    mounted_ = false;
    const std::size_t sectors = storage_.size() / kFlashSectorSize;
    if (sectors < 2) {
        return false;
    }
    slots_ = sectors * kRecordsPerSector;

    // Records are written in order inside a sector, so the newest record is
    // in the sector whose first valid record has the largest sequence.
    bool found = false;
    std::uint32_t newest = 0;
    std::size_t newest_slot = 0;
    for (std::size_t sector = 0; sector < sectors; ++sector) {
        RecordBytes record{};
        const std::size_t first = sector * kRecordsPerSector;
        if (!read_slot(first, record)) {
            return false;
        }
        if (!record_valid(record)) {
            continue;
        }
        const std::uint32_t sequence = record_sequence(record);
        if (!found || sequence > newest) {
            found = true;
            newest = sequence;
            newest_slot = first;
        }
    }

    if (found) {
        const std::size_t sector_start = newest_slot;
        for (std::size_t slot = sector_start + 1;
             slot < sector_start + kRecordsPerSector; ++slot) {
            RecordBytes record{};
            if (!read_slot(slot, record)) {
                return false;
            }
            if (record_valid(record) && record_sequence(record) > newest) {
                newest = record_sequence(record);
                newest_slot = slot;
            }
        }
        head_ = (newest_slot + 1) % slots_;
        next_sequence_ = newest + 1;
    } else {
        head_ = 0;
        next_sequence_ = 0;
    }
    mounted_ = true;
    return prepare_head();
}

bool RecordLog::prepare_head() {
    // Skips slots that are not erased (a torn write after the newest record)
    // and erases a sector before the head enters it.
    for (std::size_t attempt = 0; attempt <= slots_; ++attempt) {
        if (head_ % kRecordsPerSector == 0) {
            RecordBytes record{};
            if (!read_slot(head_, record)) {
                return false;
            }
            if (!all_erased(record)) {
                if (!storage_.erase_sector(head_ / kRecordsPerSector)) {
                    return false;
                }
            }
            return true;
        }
        RecordBytes record{};
        if (!read_slot(head_, record)) {
            return false;
        }
        if (all_erased(record)) {
            return true;
        }
        head_ = (head_ + 1) % slots_;
    }
    return false;
}

bool RecordLog::append(RecordBytes& record) {
    if (!mounted_) {
        return false;
    }
    if (next_sequence_ == kInvalidSequence) {
        next_sequence_ = 0;
    }
    put_u32(record.data(), next_sequence_);
    record[kRecordSize - 1] = crc8(record.data(), kRecordSize - 1);
    if (!storage_.write(head_ * kRecordSize, record.data(), kRecordSize)) {
        return false;
    }
    ++next_sequence_;
    head_ = (head_ + 1) % slots_;
    return prepare_head();
}

std::size_t RecordLog::read_latest(std::size_t max_records, Visitor visit,
                                   void* context) {
    if (!mounted_ || visit == nullptr) {
        return 0;
    }
    std::size_t visited = 0;
    std::size_t slot = head_;
    bool have_previous = false;
    std::uint32_t previous = 0;
    while (visited < max_records && visited < slots_) {
        slot = (slot + slots_ - 1) % slots_;
        RecordBytes record{};
        if (!read_slot(slot, record) || !record_valid(record)) {
            break;
        }
        const std::uint32_t sequence = record_sequence(record);
        if (have_previous && sequence >= previous) {
            break;
        }
        have_previous = true;
        previous = sequence;
        ++visited;
        if (!visit(record, context)) {
            break;
        }
    }
    return visited;
}

RecordBytes encode_history(const HistoryEntry& entry) noexcept {
    RecordBytes record{};
    put_u32(record.data(), entry.sequence);
    put_u32(record.data() + 4, entry.unix_time);
    record[8] = static_cast<std::uint8_t>(entry.state);
    record[9] = static_cast<std::uint8_t>((entry.alarm ? 0x01U : 0U) |
                                          (entry.learning ? 0x02U : 0U));
    put_u16(record.data() + 10, to_centi_unsigned(entry.ewma));
    put_u16(record.data() + 12, static_cast<std::uint16_t>(
                                    to_scaled_signed(entry.delta_t_c, 100.0F)));
    record[14] = entry.top_feature;
    record[15] = crc8(record.data(), kRecordSize - 1);
    return record;
}

bool decode_history(const RecordBytes& record, HistoryEntry& entry) noexcept {
    if (!record_valid(record) || !valid_state(record[8])) {
        return false;
    }
    entry.sequence = record_sequence(record);
    entry.unix_time = record_time(record);
    entry.state = static_cast<MachineState>(record[8]);
    entry.alarm = (record[9] & 0x01U) != 0U;
    entry.learning = (record[9] & 0x02U) != 0U;
    entry.ewma = static_cast<float>(get_u16(record.data() + 10)) / 100.0F;
    entry.delta_t_c =
        static_cast<float>(static_cast<std::int16_t>(get_u16(record.data() + 12))) /
        100.0F;
    entry.top_feature = record[14];
    return true;
}

const char* to_string(EventType type) noexcept {
    switch (type) {
        case EventType::Boot:
            return "boot";
        case EventType::AlarmRaised:
            return "alarm_raised";
        case EventType::AlarmCleared:
            return "alarm_cleared";
        case EventType::LearnStarted:
            return "learn_started";
        case EventType::LearnDone:
            return "learn_done";
        case EventType::LearnFailed:
            return "learn_failed";
    }
    return "unknown";
}

RecordBytes encode_event(const EventEntry& entry) noexcept {
    RecordBytes record{};
    put_u32(record.data(), entry.sequence);
    put_u32(record.data() + 4, entry.unix_time);
    record[8] = static_cast<std::uint8_t>(entry.type);
    record[9] = static_cast<std::uint8_t>(entry.state);
    record[10] = entry.top_feature;
    put_u16(record.data() + 11, to_centi_unsigned(entry.ewma));
    put_u16(record.data() + 13, static_cast<std::uint16_t>(
                                    to_scaled_signed(entry.top_z, 10.0F)));
    record[15] = crc8(record.data(), kRecordSize - 1);
    return record;
}

bool decode_event(const RecordBytes& record, EventEntry& entry) noexcept {
    if (!record_valid(record) || record[8] < 1U || record[8] > 6U ||
        !valid_state(record[9])) {
        return false;
    }
    entry.sequence = record_sequence(record);
    entry.unix_time = record_time(record);
    entry.type = static_cast<EventType>(record[8]);
    entry.state = static_cast<MachineState>(record[9]);
    entry.top_feature = record[10];
    entry.ewma = static_cast<float>(get_u16(record.data() + 11)) / 100.0F;
    entry.top_z =
        static_cast<float>(static_cast<std::int16_t>(get_u16(record.data() + 13))) /
        10.0F;
    return true;
}

}  // namespace mc
