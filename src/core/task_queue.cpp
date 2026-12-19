#include "execfabric/task_queue.hpp"

#include <utility>

namespace execfabric {

bool TaskQueue::LowerPriority::operator()(const Entry& left, const Entry& right) const {
    if (left.task.priority != right.task.priority) {
        return left.task.priority < right.task.priority;
    }
    return left.sequence > right.sequence;
}

bool TaskQueue::push(Task task) {
    {
        std::lock_guard lock(mutex_);
        if (closed_) {
            return false;
        }
        tasks_.push(Entry{std::move(task), next_sequence_++});
    }
    ready_.notify_one();
    return true;
}

std::optional<Task> TaskQueue::wait_pop() {
    std::unique_lock lock(mutex_);
    ready_.wait(lock, [this] { return closed_ || !tasks_.empty(); });
    if (tasks_.empty()) {
        return std::nullopt;
    }
    Task task = tasks_.top().task;
    tasks_.pop();
    return task;
}

void TaskQueue::close() {
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
    }
    ready_.notify_all();
}

}  // namespace execfabric
