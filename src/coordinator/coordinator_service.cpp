#include "execfabric/coordinator_service.hpp"

#include <algorithm>

namespace execfabric {

grpc::Status CoordinatorService::SubmitTask(grpc::ServerContext*, const v1::SubmitTaskRequest* request,
                                            v1::SubmitTaskResponse* response) {
    if (request->handler_type().empty() || request->payload().size() > 65536) {
        return {grpc::StatusCode::INVALID_ARGUMENT, "handler type and payload size are invalid"};
    }
    std::lock_guard lock(mutex_);
    const auto id = next_task_id_++;
    tasks_.emplace(id, TaskRecord{*request});
    ready_.push_back(id);
    response->set_task_id(id);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::GetTask(grpc::ServerContext*, const v1::GetTaskRequest* request,
                                         v1::GetTaskResponse* response) {
    std::lock_guard lock(mutex_);
    const auto found = tasks_.find(request->task_id());
    if (found == tasks_.end()) {
        response->set_found(false);
        return grpc::Status::OK;
    }
    const auto& task = found->second;
    response->set_found(true);
    response->set_task_id(request->task_id());
    response->set_state(task.state);
    response->set_worker_id(task.worker_id);
    response->set_attempt(task.attempt);
    response->set_result(task.result);
    response->set_error(task.error);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::RegisterWorker(grpc::ServerContext*, const v1::RegisterWorkerRequest* request,
                                                 v1::RegisterWorkerResponse* response) {
    if (request->worker_id().empty() || request->capacity() == 0 || request->capacity() > 256 ||
        request->process_instance_id().empty()) {
        return {grpc::StatusCode::INVALID_ARGUMENT, "worker ID, process instance ID, and capacity 1..256 are required"};
    }
    std::lock_guard lock(mutex_);
    if (const auto existing = process_sessions_.find(request->process_instance_id());
        existing != process_sessions_.end()) {
        const auto& worker = workers_.at(existing->second);
        if (worker.worker_id != request->worker_id() || worker.capacity != request->capacity()) {
            return {grpc::StatusCode::ALREADY_EXISTS, "process instance was registered with different settings"};
        }
        response->set_session_id(existing->second);
        return grpc::Status::OK;
    }
    const auto session = "session-" + std::to_string(next_session_id_++);
    workers_.emplace(session, WorkerRecord{request->worker_id(), request->capacity(), 0, {}});
    process_sessions_.emplace(request->process_instance_id(), session);
    response->set_session_id(session);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::AcknowledgeAcquisition(
    grpc::ServerContext*, const v1::AcknowledgeAcquisitionRequest* request,
    v1::AcknowledgeAcquisitionResponse* response) {
    std::lock_guard lock(mutex_);
    const auto worker = workers_.find(request->session_id());
    if (worker == workers_.end()) return {grpc::StatusCode::UNAUTHENTICATED, "unknown worker session"};
    const auto slot = worker->second.slots.find(request->slot_id());
    if (slot == worker->second.slots.end()) return {grpc::StatusCode::NOT_FOUND, "unknown acquisition slot"};
    auto& state = slot->second;
    if (state.last_ack_sequence == request->sequence() &&
        state.last_ack_request_id == request->request_id()) {
        response->set_acknowledged(true);
        response->set_duplicate(true);
        return grpc::Status::OK;
    }
    if (state.pending_request_id != request->request_id() ||
        state.next_sequence != request->sequence()) {
        return {grpc::StatusCode::NOT_FOUND, "unknown acquisition request"};
    }
    state.last_ack_request_id = state.pending_request_id;
    state.last_ack_sequence = state.next_sequence;
    state.pending_request_id.clear();
    state.pending_response.Clear();
    ++state.next_sequence;
    response->set_acknowledged(true);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::AcquireTask(grpc::ServerContext*, const v1::AcquireTaskRequest* request,
                                              v1::AcquireTaskResponse* response) {
    if (request->request_id().empty() || request->sequence() == 0) {
        return {grpc::StatusCode::INVALID_ARGUMENT, "request ID and positive sequence are required"};
    }
    std::lock_guard lock(mutex_);
    const auto worker_it = workers_.find(request->session_id());
    if (worker_it == workers_.end()) {
        return {grpc::StatusCode::UNAUTHENTICATED, "unknown worker session"};
    }
    auto& worker = worker_it->second;
    if (request->slot_id() >= worker.capacity) {
        return {grpc::StatusCode::INVALID_ARGUMENT, "slot ID exceeds registered capacity"};
    }
    auto& slot = worker.slots[request->slot_id()];
    if (request->sequence() < slot.next_sequence) {
        response->Clear();
        return grpc::Status::OK;
    }
    if (request->sequence() != slot.next_sequence)
        return {grpc::StatusCode::FAILED_PRECONDITION, "acquisition sequence is out of order"};
    if (!slot.pending_request_id.empty()) {
        if (slot.pending_request_id != request->request_id())
            return {grpc::StatusCode::FAILED_PRECONDITION, "slot already has an unresolved acquisition"};
        *response = slot.pending_response;
        return grpc::Status::OK;
    }
    if (worker.outstanding >= worker.capacity) {
        return {grpc::StatusCode::RESOURCE_EXHAUSTED, "worker has no free capacity"};
    }
    auto ready = ready_.end();
    for (auto candidate = ready_.begin(); candidate != ready_.end(); ++candidate) {
        if (tasks_.at(*candidate).state != v1::QUEUED) continue;
        if (ready == ready_.end() ||
            tasks_.at(*candidate).request.priority() > tasks_.at(*ready).request.priority()) {
            ready = candidate;
        }
    }
    if (ready == ready_.end()) {
        slot.pending_request_id = request->request_id();
        slot.pending_response.Clear();
        return grpc::Status::OK;
    }
    const auto task_id = *ready;
    ready_.erase(ready);
    auto& task = tasks_.at(task_id);
    task.state = v1::ASSIGNED;
    task.worker_id = worker.worker_id;
    task.session_id = request->session_id();
    ++task.attempt;
    ++worker.outstanding;
    response->set_has_task(true);
    response->set_task_id(task_id);
    response->set_priority(task.request.priority());
    response->set_handler_type(task.request.handler_type());
    response->set_payload(task.request.payload());
    response->set_attempt(task.attempt);
    slot.pending_request_id = request->request_id();
    slot.pending_response = *response;
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::ReportCompletion(grpc::ServerContext*, const v1::ReportCompletionRequest* request,
                                                   v1::ReportCompletionResponse* response) {
    std::lock_guard lock(mutex_);
    const auto task_it = tasks_.find(request->task_id());
    if (task_it == tasks_.end()) {
        return {grpc::StatusCode::NOT_FOUND, "unknown task"};
    }
    auto& task = task_it->second;
    if (task.session_id == request->session_id() && task.attempt == request->attempt() &&
        (task.state == v1::SUCCEEDED || task.state == v1::FAILED)) {
        const bool same = task.completion_succeeded == request->succeeded() &&
                          task.result == request->result() && task.error == request->error();
        if (same) {
            response->set_accepted(true);
            response->set_duplicate(true);
            return grpc::Status::OK;
        }
    }
    if (task.state != v1::ASSIGNED || task.session_id != request->session_id() ||
        task.attempt != request->attempt()) {
        return {grpc::StatusCode::FAILED_PRECONDITION, "stale or mismatched completion"};
    }
    task.completion_succeeded = request->succeeded();
    task.result = request->result();
    task.error = request->error();
    task.state = request->succeeded() ? v1::SUCCEEDED : v1::FAILED;
    const auto worker_it = workers_.find(request->session_id());
    if (worker_it != workers_.end() && worker_it->second.outstanding > 0) {
        --worker_it->second.outstanding;
    }
    response->set_accepted(true);
    return grpc::Status::OK;
}

}  // namespace execfabric
