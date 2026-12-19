#pragma once

#include "execfabric/handler_registry.hpp"
#include "execfabric/task.hpp"
#include "execfabric/thread_pool.hpp"

#include <cstddef>
#include <functional>
#include <memory>

namespace execfabric {

class LocalExecutor {
public:
    using Completion = std::function<void(TaskOutcome)>;

    LocalExecutor(std::size_t thread_count, const HandlerRegistry& handlers,
                  Completion completion = {});
    bool submit(Task task);
    void shutdown();

private:
    void execute(Task task);

    const HandlerRegistry& handlers_;
    Completion completion_;
    ThreadPool pool_;
};

}  // namespace execfabric
