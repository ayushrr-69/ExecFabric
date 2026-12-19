#include "execfabric.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

namespace {
void set_deadline(grpc::ClientContext& context) {
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
}
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: execfabric_cli <address> submit <handler> <priority> <payload> [attempt-limit]\n"
                     "       execfabric_cli <address> status <task-id>\n"
                     "       execfabric_cli <address> metrics\n";
        return 2;
    }
    auto channel = grpc::CreateChannel(argv[1], grpc::InsecureChannelCredentials());
    auto stub = execfabric::v1::Coordinator::NewStub(channel);
    const std::string command = argv[2];
    grpc::Status status;
    if (command == "submit" && (argc == 6 || argc == 7)) {
        execfabric::v1::SubmitTaskRequest request;
        request.set_handler_type(argv[3]);
        request.set_priority(std::stoi(argv[4]));
        request.set_payload(argv[5]);
        if (argc == 7) request.set_attempt_limit(static_cast<std::uint32_t>(std::stoul(argv[6])));
        execfabric::v1::SubmitTaskResponse response;
        grpc::ClientContext context;
        set_deadline(context);
        status = stub->SubmitTask(&context, request, &response);
        if (!status.ok()) {
            std::cerr << "Submit failed: " << status.error_message() << '\n';
            return 1;
        }
        std::cout << response.task_id() << '\n';
        return 0;
    }
    if (command == "status" && argc == 4) {
        execfabric::v1::GetTaskRequest request;
        request.set_task_id(std::stoull(argv[3]));
        execfabric::v1::GetTaskResponse response;
        grpc::ClientContext context;
        set_deadline(context);
        status = stub->GetTask(&context, request, &response);
        if (!status.ok()) {
            std::cerr << "Status query failed: " << status.error_message() << '\n';
            return 1;
        }
        if (!response.found()) {
            std::cerr << "Task not found\n";
            return 1;
        }
        std::cout << "task=" << response.task_id() << " state=" << execfabric::v1::TaskState_Name(response.state())
                  << " worker=" << response.worker_id() << " attempt=" << response.attempt()
                  << " result=" << response.result() << " error=" << response.error() << '\n';
        return 0;
    }
    if (command == "metrics" && argc == 3) {
        execfabric::v1::GetMetricsRequest request;
        execfabric::v1::GetMetricsResponse response;
        grpc::ClientContext context;
        set_deadline(context);
        status = stub->GetMetrics(&context, request, &response);
        if (!status.ok()) {
            std::cerr << "Metrics query failed: " << status.error_message() << '\n';
            return 1;
        }
        std::cout << "tasks=" << response.total_tasks()
                  << " queued=" << response.queued_tasks()
                  << " assigned=" << response.assigned_tasks()
                  << " succeeded=" << response.succeeded_tasks()
                  << " failed=" << response.failed_tasks()
                  << " attempts=" << response.assignment_attempts()
                  << " retries=" << response.retries()
                  << " completions=" << response.accepted_completions()
                  << " lease_expirations=" << response.lease_expirations()
                  << " restart_recoveries=" << response.restart_recoveries()
                  << " workers=" << response.registered_workers()
                  << " capacity_slots=" << response.worker_capacity_slots()
                  << " outstanding=" << response.worker_outstanding_assignments() << '\n';
        return 0;
    }
    std::cerr << "Invalid command or arguments\n";
    return 2;
}

