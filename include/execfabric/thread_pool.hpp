#pragma once

#include "execfabric/task_queue.hpp"

#include <cstddef>
#include <functional>
#include <thread>
#include <vector>

namespace execfabric {

class ThreadPool {
public:
    using TaskFunction = std::function<void(Task)>;

    ThreadPool(std::size_t thread_count, TaskFunction task_function);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    bool submit(Task task);
    void shutdown();

private:
    void run();

    TaskQueue queue_;
    TaskFunction task_function_;
    std::vector<std::thread> workers_;
};

}  // namespace execfabric
