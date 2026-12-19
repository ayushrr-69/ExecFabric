#include "execfabric.grpc.pb.h"
#include "execfabric/handler_registry.hpp"
#include "execfabric/local_executor.hpp"

#include <grpcpp/grpcpp.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
std::atomic<bool> running{true};
void stop(int) { running = false; }
}

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "Usage: execfabric_worker <address> <worker-id> [capacity]\n";
        return 2;
    }
    const std::string address = argv[1];
    const std::string worker_id = argv[2];
    const std::size_t capacity = argc == 4 ? std::stoul(argv[3]) : 2;
    auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
    auto stub = execfabric::v1::Coordinator::NewStub(channel);
    execfabric::v1::RegisterWorkerRequest registration;
    registration.set_worker_id(worker_id);
    registration.set_capacity(static_cast<std::uint32_t>(capacity));
    execfabric::v1::RegisterWorkerResponse registered;
    grpc::ClientContext registration_context;
    registration_context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
    auto status = stub->RegisterWorker(&registration_context, registration, &registered);
    if (!status.ok()) {
        std::cerr << "Worker registration failed: " << status.error_message() << '\n';
        return 1;
    }
    const std::string session_id = registered.session_id();

    execfabric::HandlerRegistry handlers;
    handlers.register_handler("echo", [worker_id](const std::string& payload) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        return worker_id + ":" + payload;
    });
    handlers.register_handler("uppercase", [worker_id](const std::string& payload) {
        std::string result = payload;
        for (char& character : result) {
            if (character >= 'a' && character <= 'z') character = static_cast<char>(character - 'a' + 'A');
        }
        return worker_id + ":" + result;
    });

    std::mutex completion_mutex;
    std::vector<execfabric::TaskOutcome> completions;
    execfabric::LocalExecutor executor(capacity, handlers, [&](execfabric::TaskOutcome outcome) {
        std::lock_guard lock(completion_mutex);
        completions.push_back(std::move(outcome));
    });

    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    std::uint64_t request_counter = 1;
    while (running) {
        // Resolve finished local work before asking for another assignment.
        std::vector<execfabric::TaskOutcome> ready;
        {
            std::lock_guard lock(completion_mutex);
            ready.swap(completions);
        }
        for (const auto& outcome : ready) {
            execfabric::v1::ReportCompletionRequest report;
            report.set_session_id(session_id);
            report.set_task_id(outcome.task_id);
            report.set_attempt(1);
            report.set_succeeded(outcome.succeeded);
            report.set_result(outcome.result);
            report.set_error(outcome.error);
            execfabric::v1::ReportCompletionResponse acknowledged;
            grpc::ClientContext context;
            context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
            status = stub->ReportCompletion(&context, report, &acknowledged);
            if (!status.ok()) std::cerr << "Completion report failed: " << status.error_message() << '\n';
        }

        execfabric::v1::AcquireTaskRequest request;
        request.set_session_id(session_id);
        request.set_request_id(worker_id + "-" + std::to_string(request_counter));
        execfabric::v1::AcquireTaskResponse assignment;
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));
        status = stub->AcquireTask(&context, request, &assignment);
        if (status.error_code() == grpc::StatusCode::DEADLINE_EXCEEDED ||
            status.error_code() == grpc::StatusCode::UNAVAILABLE) {
            // Keep the same request ID. The coordinator replays its original grant.
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        if (!status.ok()) {
            std::cerr << "Acquire failed: " << status.error_message() << '\n';
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        ++request_counter;
        if (!assignment.has_task()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        executor.submit({assignment.task_id(), assignment.priority(), assignment.handler_type(), assignment.payload()});
    }
    executor.shutdown();
    return 0;
}
