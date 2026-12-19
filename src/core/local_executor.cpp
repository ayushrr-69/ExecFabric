#include "execfabric/local_executor.hpp"

#include <exception>
#include <stdexcept>
#include <utility>

namespace execfabric {

LocalExecutor::LocalExecutor(std::size_t thread_count, const HandlerRegistry& handlers,
                             Completion completion)
    : handlers_(handlers),
      completion_(std::move(completion)),
      pool_(thread_count, [this](Task task) { execute(std::move(task)); }) {}

bool LocalExecutor::submit(Task task) {
    return pool_.submit(std::move(task));
}

void LocalExecutor::shutdown() {
    pool_.shutdown();
}

std::size_t LocalExecutor::completion_failures() const noexcept {
    return completion_failures_.load();
}

void LocalExecutor::execute(Task task) {
    TaskOutcome outcome{task.id, false, {}, {}, task.attempt};
    try {
        const auto handler = handlers_.find(task.handler_type);
        if (!handler) {
            throw std::runtime_error("No handler registered for type: " + task.handler_type);
        }
        outcome.result = handler(task.payload);
        outcome.succeeded = true;
    } catch (const std::exception& error) {
        outcome.error = error.what();
    } catch (...) {
        outcome.error = "Unknown handler exception";
    }
    if (completion_) {
        try {
            completion_(std::move(outcome));
        } catch (...) {
            completion_failures_.fetch_add(1);
        }
    }
}

}  // namespace execfabric
