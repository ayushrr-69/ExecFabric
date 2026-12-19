#pragma once

#include <cstdint>
#include <string>

namespace execfabric {

struct Task {
    std::uint64_t id{};
    int priority{};
    std::string handler_type;
    std::string payload;
};

struct TaskOutcome {
    std::uint64_t task_id{};
    bool succeeded{};
    std::string result;
    std::string error;
};

}  // namespace execfabric
