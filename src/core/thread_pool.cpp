#include "execfabric/thread_pool.hpp"

#include <stdexcept>
#include <utility>

namespace execfabric {
namespace {
thread_local const ThreadPool* active_pool = nullptr;
}

ThreadPool::ThreadPool(std::size_t thread_count, TaskFunction task_function)
    : task_function_(std::move(task_function)) {
    if (thread_count == 0 || !task_function_) {
        throw std::invalid_argument("ThreadPool requires workers and a task function");
    }
    try {
        workers_.reserve(thread_count);
        for (std::size_t index = 0; index < thread_count; ++index) {
            workers_.emplace_back([this] { run(); });
        }
    } catch (...) {
        queue_.close();
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        throw;
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

bool ThreadPool::submit(Task task) {
    return queue_.push(std::move(task));
}

void ThreadPool::shutdown() {
    if (active_pool == this) {
        throw std::logic_error("ThreadPool::shutdown cannot run on a worker thread");
    }
    std::lock_guard shutdown_lock(shutdown_mutex_);
    queue_.close();
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void ThreadPool::run() {
    active_pool = this;
    while (auto task = queue_.wait_pop()) {
        try {
            task_function_(std::move(*task));
        } catch (...) {
            // Keep an unexpected callback failure from terminating the worker.
        }
    }
    active_pool = nullptr;
}

}  // namespace execfabric
