#pragma once

#include "execfabric.grpc.pb.h"

#include <cstdint>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <sqlite3.h>

namespace execfabric {

class CoordinatorService final : public v1::Coordinator::Service {
public:
    explicit CoordinatorService(const std::string& database_path = ":memory:",
                                std::chrono::milliseconds lease_duration = std::chrono::seconds(10),
                                std::function<std::int64_t()> clock = {});
    ~CoordinatorService() override;
    CoordinatorService(const CoordinatorService&) = delete;
    CoordinatorService& operator=(const CoordinatorService&) = delete;
    grpc::Status ExpireLeases();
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
    grpc::Status Heartbeat(grpc::ServerContext*, const v1::HeartbeatRequest*,
                           v1::HeartbeatResponse*) override;
    grpc::Status GetMetrics(grpc::ServerContext*, const v1::GetMetricsRequest*,
                            v1::GetMetricsResponse*) override;

private:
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
        std::chrono::steady_clock::time_point last_heartbeat;
        std::unordered_map<std::uint32_t, SlotRecord> slots;
    };

    std::mutex mutex_;
    std::uint64_t next_session_id_{1};
    std::uint64_t coordinator_epoch_{};
    sqlite3* database_{};
    std::chrono::milliseconds lease_duration_;
    std::function<std::int64_t()> clock_;
    std::unordered_map<std::string, WorkerRecord> workers_;
    std::unordered_map<std::string, std::string> process_sessions_;
};

}  // namespace execfabric

