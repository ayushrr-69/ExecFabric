#include "execfabric.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

struct TaskSample {
    std::uint64_t id{};
    Clock::time_point submitted;
    Clock::time_point completed;
    bool terminal{};
};

double percentile(std::vector<double> values, double quantile) {
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(std::ceil(quantile * values.size())) - 1;
    return values[std::min(index, values.size() - 1)];
}

void set_deadline(grpc::ClientContext& context, std::chrono::seconds timeout) {
    context.set_deadline(std::chrono::system_clock::now() + timeout);
}
}

int main(int argc, char** argv) {
    if (argc != 7) {
        std::cerr << "Usage: execfabric_grpc_benchmark <address> <handler> <tasks> <workers> <capacity> <trial>\n";
        return 2;
    }
    try {
        const std::string address = argv[1];
        const std::string handler = argv[2];
        const auto task_count = std::stoull(argv[3]);
        const auto workers = std::stoul(argv[4]);
        const auto capacity = std::stoul(argv[5]);
        const auto trial = std::stoul(argv[6]);
        if (task_count == 0 || workers == 0 || capacity == 0 || trial == 0 ||
            (handler != "benchmark_delay" && handler != "cpu_bound")) {
            throw std::invalid_argument("positive task/configuration values and a supported workload are required");
        }

        auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
        auto stub = execfabric::v1::Coordinator::NewStub(channel);
        std::vector<TaskSample> tasks;
        tasks.reserve(task_count);
        const auto batch_started = Clock::now();

        for (std::uint64_t index = 0; index < task_count; ++index) {
            execfabric::v1::SubmitTaskRequest request;
            request.set_handler_type(handler);
            request.set_payload("bench-" + std::to_string(trial) + "-" + std::to_string(index));
            request.set_priority(0);
            request.set_attempt_limit(1);
            execfabric::v1::SubmitTaskResponse response;
            grpc::ClientContext context;
            set_deadline(context, std::chrono::seconds(10));
            const auto submitted = Clock::now();
            const auto status = stub->SubmitTask(&context, request, &response);
            if (!status.ok()) throw std::runtime_error("SubmitTask failed: " + status.error_message());
            tasks.push_back({response.task_id(), submitted, {}, false});
        }
        const auto submissions_finished = Clock::now();

        std::size_t remaining = tasks.size();
        const auto deadline = Clock::now() + std::chrono::minutes(5);
        while (remaining != 0 && Clock::now() < deadline) {
            bool observed_any = false;
            for (auto& task : tasks) {
                if (task.terminal) continue;
                execfabric::v1::GetTaskRequest request;
                request.set_task_id(task.id);
                execfabric::v1::GetTaskResponse response;
                grpc::ClientContext context;
                set_deadline(context, std::chrono::seconds(10));
                const auto status = stub->GetTask(&context, request, &response);
                if (!status.ok()) throw std::runtime_error("GetTask failed: " + status.error_message());
                if (!response.found()) throw std::runtime_error("submitted task disappeared from coordinator");
                if (response.state() == execfabric::v1::FAILED)
                    throw std::runtime_error("task failed: " + response.error());
                if (response.state() == execfabric::v1::SUCCEEDED) {
                    task.terminal = true;
                    task.completed = Clock::now();
                    --remaining;
                    observed_any = true;
                }
            }
            if (!observed_any && remaining != 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (remaining != 0) throw std::runtime_error("timed out waiting for successful task outcomes");

        const auto finished = Clock::now();
        const double submission_seconds = std::chrono::duration<double>(submissions_finished - batch_started).count();
        const double completion_seconds = std::chrono::duration<double>(finished - batch_started).count();
        std::vector<double> latencies_ms;
        latencies_ms.reserve(tasks.size());
        for (const auto& task : tasks)
            latencies_ms.push_back(std::chrono::duration<double, std::milli>(task.completed - task.submitted).count());

        std::cout << std::fixed << std::setprecision(3)
                  << "{\"handler\":\"" << handler << "\",\"tasks\":" << task_count
                  << ",\"workers\":" << workers << ",\"capacity_per_worker\":" << capacity
                  << ",\"trial\":" << trial << ",\"submission_seconds\":" << submission_seconds
                  << ",\"submission_tasks_per_second\":" << task_count / submission_seconds
                  << ",\"completion_seconds\":" << completion_seconds
                  << ",\"completion_tasks_per_second\":" << task_count / completion_seconds
                  << ",\"latency_p50_ms\":" << percentile(latencies_ms, 0.50)
                  << ",\"latency_p95_ms\":" << percentile(latencies_ms, 0.95)
                  << ",\"latency_p99_ms\":" << percentile(latencies_ms, 0.99)
                  << ",\"latency_samples_ms\":[";
        for (std::size_t index = 0; index < latencies_ms.size(); ++index) {
            if (index) std::cout << ',';
            std::cout << latencies_ms[index];
        }
        std::cout << "]}\n";
    } catch (const std::exception& error) {
        std::cerr << "gRPC benchmark failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
