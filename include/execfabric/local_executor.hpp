#pragma once

#include "execfabric/handler_registry.hpp"
#include "execfabric/task.hpp"
#include "execfabric/thread_pool.hpp"

#include <cstddef>
#include <functional>
#include <atomic>

namespace execfabric {

class LocalExecutor {
public:
    using Completion = std::function<void(TaskOutcome)>;

    // handlers must outlive this executor. Handlers may run concurrently and
    // must synchronize any shared state they modify. Completion callbacks also
    // run concurrently on worker threads and must be thread-safe.
    LocalExecutor(std::size_t thread_count, const HandlerRegistry& handlers,
                  Completion completion = {});
    LocalExecutor(std::size_t thread_count, HandlerRegistry&& handlers,
                  Completion completion = {}) = delete;
    LocalExecutor(std::size_t thread_count, const HandlerRegistry&& handlers,
                  Completion completion = {}) = delete;
    bool submit(Task task);
    // Concurrent external callers are serialized. Calling from a handler or
    // completion callback throws std::logic_error to prevent self-join.
    void shutdown();
    std::size_t completion_failures() const noexcept;

private:
    void execute(Task task);

    const HandlerRegistry& handlers_;
    Completion completion_;
    std::atomic_size_t completion_failures_{};
    ThreadPool pool_;
};

}  // namespace execfabric
