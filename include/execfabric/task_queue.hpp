#pragma once

#include "execfabric/task.hpp"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <queue>
#include <vector>

namespace execfabric {

class TaskQueue {
public:
    bool push(Task task);
    std::optional<Task> wait_pop();
    void close();

private:
    struct Entry {
        Task task;
        std::uint64_t sequence{};
    };
    struct LowerPriority {
        bool operator()(const Entry& left, const Entry& right) const;
    };

    std::mutex mutex_;
    std::condition_variable ready_;
    std::priority_queue<Entry, std::vector<Entry>, LowerPriority> tasks_;
    std::uint64_t next_sequence_{};
    bool closed_{};
};

}  // namespace execfabric
