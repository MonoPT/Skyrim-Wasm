#pragma once

#include <cstdint>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace skyrim_wasm {

struct DurableTaskRecord {
    std::uint32_t task_id{0};
    std::uint32_t stage{0};
    std::int32_t acc{0};
    std::uint8_t consumed{0};
    std::uint8_t pad[3]{};
};

static_assert(sizeof(DurableTaskRecord) == 16);

class DurableTaskStore {
  public:
    static constexpr std::uint32_t kRecordType = 0x434F4E54; // 'CONT'
    static constexpr std::uint32_t kSchemaVersion = 1;
    static constexpr std::uint64_t kModuleSchemaHash = 0x4730365F56310001ULL;
    static constexpr std::uint32_t kMaxTasks = 1024;

    void Revert() {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.clear();
        next_task_id_ = 1;
    }

    std::uint32_t StartTask(std::int32_t acc) {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::uint32_t id = next_task_id_++;
        tasks_[id] = DurableTaskRecord{id, 1, acc, 0, {}};
        return id;
    }

    bool IsReady(std::uint32_t task_id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = tasks_.find(task_id);
        return it != tasks_.end() && it->second.stage == 1 && it->second.consumed == 0;
    }

    bool TryConsumeForFinish(std::uint32_t task_id, std::int32_t &out_acc) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = tasks_.find(task_id);
        if (it == tasks_.end() || it->second.stage != 1 || it->second.consumed != 0) {
            return false;
        }
        it->second.consumed = 1;
        it->second.stage = 2;
        out_acc = it->second.acc;
        return true;
    }

    std::vector<std::uint8_t> Serialize() const {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::uint32_t count = static_cast<std::uint32_t>(tasks_.size());
        std::vector<std::uint8_t> out;
        out.resize(sizeof(Header) + static_cast<std::size_t>(count) * sizeof(DurableTaskRecord));

        Header hdr{kSchemaVersion, count, next_task_id_, 0, kModuleSchemaHash};
        std::memcpy(out.data(), &hdr, sizeof(hdr));

        std::size_t offset = sizeof(Header);
        for (const auto &[id, rec] : tasks_) {
            (void)id;
            std::memcpy(out.data() + offset, &rec, sizeof(rec));
            offset += sizeof(rec);
        }
        return out;
    }

    bool Deserialize(std::span<const std::uint8_t> data, std::string *err = nullptr) {
        if (data.size() < sizeof(Header)) {
            if (err != nullptr) {
                *err = "truncated header";
            }
            return false;
        }
        Header hdr{};
        std::memcpy(&hdr, data.data(), sizeof(hdr));
        if (hdr.version != kSchemaVersion) {
            if (err != nullptr) {
                *err = "schema version mismatch";
            }
            return false;
        }
        if (hdr.module_hash != kModuleSchemaHash) {
            if (err != nullptr) {
                *err = "module schema hash mismatch";
            }
            return false;
        }
        if (hdr.count > kMaxTasks) {
            if (err != nullptr) {
                *err = "task count exceeds limit";
            }
            return false;
        }
        const std::size_t expected_size =
            sizeof(Header) + static_cast<std::size_t>(hdr.count) * sizeof(DurableTaskRecord);
        if (data.size() != expected_size) {
            if (err != nullptr) {
                *err = "record length mismatch";
            }
            return false;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.clear();
        next_task_id_ = hdr.next_task_id > 0 ? hdr.next_task_id : 1;
        std::size_t offset = sizeof(Header);
        for (std::uint32_t i = 0; i < hdr.count; ++i) {
            DurableTaskRecord rec{};
            std::memcpy(&rec, data.data() + offset, sizeof(rec));
            offset += sizeof(rec);
            tasks_[rec.task_id] = rec;
            if (rec.task_id >= next_task_id_) {
                next_task_id_ = rec.task_id + 1;
            }
        }
        return true;
    }

    std::size_t Size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return tasks_.size();
    }

  private:
    struct Header {
        std::uint32_t version;
        std::uint32_t count;
        std::uint32_t next_task_id;
        std::uint32_t reserved;
        std::uint64_t module_hash;
    };

    static_assert(sizeof(Header) == 24);

    mutable std::mutex mutex_;
    std::unordered_map<std::uint32_t, DurableTaskRecord> tasks_;
    std::uint32_t next_task_id_{1};
};

} // namespace skyrim_wasm
