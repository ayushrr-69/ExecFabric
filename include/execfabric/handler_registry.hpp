#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

namespace execfabric {

using TaskHandler = std::function<std::string(const std::string&)>;

class HandlerRegistry {
public:
    bool register_handler(std::string type, TaskHandler handler);
    TaskHandler find(const std::string& type) const;

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, TaskHandler> handlers_;
};

}  // namespace execfabric
