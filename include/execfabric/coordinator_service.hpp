#pragma once

#include "execfabric.grpc.pb.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace execfabric {

class CoordinatorService final : public v1::Coordinator::Service {
public:
    grpc::Status SubmitTask(grpc::ServerContext*, const v1::SubmitTaskRequest*,
                            v1::SubmitTaskResponse*) override;
    grpc::Status GetTask(grpc::ServerContext*, const v1::GetTaskRequest*,
                         v1::GetTaskResponse*) override;
    grpc::Status RegisterWorker(grpc::ServerContext*, const v1::RegisterWorkerRequest*,
                                v1::RegisterWorkerResponse*) override;
    grpc::Status AcquireTask(grpc::ServerContext*, const v1::AcquireTaskRequest*,
                             v1::AcquireTaskResponse*) override;
    grpc::Status AcknowledgeAcquisition(grpc::ServerContext*, const v1::AcknowledgeAcquisitionRequest*,
                                        v1::AcknowledgeAcquisitionResponse*) override;
    grpc::Status ReportCompletion(grpc::ServerContext*, const v1::ReportCompletionRequest*,
                                  v1::ReportCompletionResponse*) override;

private:
    struct TaskRecord {
        v1::SubmitTaskRequest request;
        v1::TaskState state{v1::QUEUED};
        std::string worker_id;
        std::string session_id;
        std::uint64_t attempt{};
        std::string result;
        std::string error;
        bool completion_succeeded{};
    };
    struct WorkerRecord {
        struct SlotRecord {
            std::uint64_t next_sequence{1};
            std::string pending_request_id;
            v1::AcquireTaskResponse pending_response;
            std::string last_ack_request_id;
            std::uint64_t last_ack_sequence{};
        };
        std::string worker_id;
        std::uint32_t capacity{};
        std::uint32_t outstanding{};
        std::unordered_map<std::uint32_t, SlotRecord> slots;
    };

    std::mutex mutex_;
    std::uint64_t next_task_id_{1};
    std::uint64_t next_session_id_{1};
    std::vector<std::uint64_t> ready_;
    std::unordered_map<std::uint64_t, TaskRecord> tasks_;
    std::unordered_map<std::string, WorkerRecord> workers_;
    std::unordered_map<std::string, std::string> process_sessions_;
};

}  // namespace execfabric
