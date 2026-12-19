#include "execfabric/handler_registry.hpp"

#include <utility>

namespace execfabric {

bool HandlerRegistry::register_handler(std::string type, TaskHandler handler) {
    if (type.empty() || !handler) {
        return false;
    }
    std::lock_guard lock(mutex_);
    return handlers_.emplace(std::move(type), std::move(handler)).second;
}

TaskHandler HandlerRegistry::find(const std::string& type) const {
    std::lock_guard lock(mutex_);
    const auto found = handlers_.find(type);
    return found == handlers_.end() ? TaskHandler{} : found->second;
}

}  // namespace execfabric
