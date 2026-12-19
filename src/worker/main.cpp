#include "execfabric.grpc.pb.h"
#include "execfabric/completion_report_queue.hpp"
#include "execfabric/handler_registry.hpp"
#include "execfabric/local_executor.hpp"

#include <grpcpp/grpcpp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <random>
#include <syncstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
std::atomic<bool> running{true};
void stop(int) { running.store(false); }
using Clock = std::chrono::system_clock;
constexpr int report_attempt_limit = 6;

void log_event(const std::string& event, const std::string& worker_id,
               const std::string& session_id = {}, std::uint64_t task_id = 0,
               std::uint64_t attempt = 0) {
    std::osyncstream log(std::clog);
    log << "event=" << event << " worker_id=" << worker_id;
    if (!session_id.empty()) log << " session_id=" << session_id;
    if (task_id) log << " task_id=" << task_id;
    if (attempt) log << " attempt=" << attempt;
    log << '\n' << std::flush;
}

grpc::Status report_once(execfabric::v1::Coordinator::Stub& stub,
                         const execfabric::v1::ReportCompletionRequest& report) {
    execfabric::v1::ReportCompletionResponse response;
    grpc::ClientContext context;
    context.set_deadline(Clock::now() + std::chrono::seconds(2));
    const auto status = stub.ReportCompletion(&context, report, &response);
    if (!status.ok()) return status;
    if (!response.accepted()) return {grpc::StatusCode::FAILED_PRECONDITION, "completion was not accepted"};
    return grpc::Status::OK;
}
}

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "Usage: execfabric_worker <address> <worker-id> [capacity]\n";
        return 2;
    }
    const std::string address = argv[1];
    const std::string worker_id = argv[2];
    const std::size_t capacity = argc == 4 ? std::stoul(argv[3]) : 2;
    if (capacity == 0 || capacity > 256) return 2;

    std::mt19937_64 random(std::random_device{}());
    const std::string instance_id = worker_id + "-" + std::to_string(getpid()) + "-" + std::to_string(random());
    auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
    auto stub = execfabric::v1::Coordinator::NewStub(channel);
    execfabric::v1::RegisterWorkerRequest registration;
    registration.set_worker_id(worker_id);
    registration.set_capacity(static_cast<std::uint32_t>(capacity));
    registration.set_process_instance_id(instance_id);
    execfabric::v1::RegisterWorkerResponse registered;
    grpc::Status status;
    for (int retry = 0; retry < report_attempt_limit; ++retry) {
        grpc::ClientContext register_context;
        register_context.set_deadline(Clock::now() + std::chrono::seconds(2));
        status = stub->RegisterWorker(&register_context, registration, &registered);
        if (status.ok()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100 * (retry + 1)));
    }
    if (!status.ok()) {
        std::cerr << "Worker registration failed: " << status.error_message() << '\n';
        return 1;
    }
    log_event("worker_registered", worker_id, registered.session_id());
    std::mutex session_mutex;
    std::string session_id = registered.session_id();
    auto current_session = [&] { std::lock_guard lock(session_mutex); return session_id; };

    execfabric::HandlerRegistry handlers;
    handlers.register_handler("echo", [worker_id](const std::string& payload) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        return worker_id + ":" + payload;
    });
    handlers.register_handler("slow_echo", [worker_id](const std::string& payload) {
        std::this_thread::sleep_for(std::chrono::seconds(4));
        return worker_id + ":" + payload;
    });
    handlers.register_handler("outage_echo", [worker_id](const std::string& payload) {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        return worker_id + ":" + payload;
    });
    handlers.register_handler("benchmark_delay", [worker_id](const std::string& payload) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return worker_id + ":" + payload;
    });
    handlers.register_handler("cpu_bound", [worker_id](const std::string& payload) {
        std::uint64_t value = 1469598103934665603ULL;
        for (std::uint64_t iteration = 0; iteration < 200'000; ++iteration) {
            value ^= (iteration + value) * 1099511628211ULL;
            value = (value << 7) | (value >> 57);
        }
        return worker_id + ":" + payload + ":" + std::to_string(value);
    });
    handlers.register_handler("uppercase", [worker_id](const std::string& payload) {
        std::string result = payload;
        for (char& ch : result) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        return worker_id + ":" + result;
    });

    std::mutex mutex;
    std::condition_variable changed;
    using AttemptKey = std::pair<std::uint64_t, std::uint64_t>;
    struct RunningAttempt { std::string session_id; std::uint32_t slot_id{}; };
    std::map<AttemptKey, RunningAttempt> running_attempts;
    std::deque<execfabric::v1::ReportCompletionRequest> reports;
    bool acquisition_finished = false;
    std::atomic<bool> report_delivery_failed{};

    execfabric::LocalExecutor executor(capacity, handlers, [&](execfabric::TaskOutcome outcome) {
        execfabric::v1::ReportCompletionRequest report;
        report.set_task_id(outcome.task_id);
        report.set_succeeded(outcome.succeeded);
        report.set_result(outcome.result);
        report.set_error(outcome.error);
        {
            std::lock_guard lock(mutex);
            const AttemptKey key{outcome.task_id, outcome.attempt};
            const auto attempt = running_attempts.find(key);
            if (attempt == running_attempts.end())
                throw std::logic_error("completion has no matching running attempt");
            report.set_attempt(outcome.attempt);
            report.set_session_id(attempt->second.session_id);
            running_attempts.erase(attempt);
            log_event("task_finished", worker_id, report.session_id(), report.task_id(), report.attempt());
            reports.push_back(std::move(report));
        }
        changed.notify_all();
    });

    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    std::atomic<bool> heartbeat_running{true};
    std::thread heartbeat([&] {
        while (heartbeat_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (!heartbeat_running.load()) break;
            execfabric::v1::HeartbeatRequest request;
            request.set_session_id(current_session());
            {
                std::lock_guard lock(mutex);
                for (const auto& active_attempt : running_attempts) {
                    const auto& key = active_attempt.first;
                    auto* active = request.add_active_attempts();
                    active->set_task_id(key.first);
                    active->set_attempt(key.second);
                }
            }
            execfabric::v1::HeartbeatResponse response;
            grpc::ClientContext context;
            context.set_deadline(Clock::now() + std::chrono::seconds(2));
            const auto heartbeat_status = stub->Heartbeat(&context, request, &response);
            if (heartbeat_status.error_code() == grpc::StatusCode::UNAUTHENTICATED) {
                for (int retry = 0; retry < report_attempt_limit; ++retry) {
                    execfabric::v1::RegisterWorkerResponse renewed;
                    grpc::ClientContext register_context;
                    register_context.set_deadline(Clock::now() + std::chrono::seconds(2));
                    if (stub->RegisterWorker(&register_context, registration, &renewed).ok()) {
                        std::lock_guard lock(session_mutex);
                        session_id = renewed.session_id();
                        log_event("worker_reregistered", worker_id, session_id);
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(100 * (retry + 1)));
                }
            }
        }
    });
    std::vector<std::thread> acquirers;
    for (std::size_t slot = 0; slot < capacity; ++slot) {
        acquirers.emplace_back([&, slot] {
            std::uint64_t sequence = 1;
            std::string sequence_session;
            while (running.load()) {
                bool local_slot_busy = false;
                {
                    std::lock_guard lock(mutex);
                    for (const auto& attempt : running_attempts) {
                        if (attempt.second.slot_id == slot) { local_slot_busy = true; break; }
                    }
                }
                if (local_slot_busy) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    continue;
                }
                const auto acquisition_session = current_session();
                if (sequence_session != acquisition_session) {
                    sequence_session = acquisition_session;
                    sequence = 1;
                }
                const auto request_id = instance_id + "-" + std::to_string(slot) + "-" + std::to_string(sequence);
                execfabric::v1::AcquireTaskRequest request;
                request.set_session_id(acquisition_session);
                request.set_request_id(request_id);
                request.set_slot_id(static_cast<std::uint32_t>(slot));
                request.set_sequence(sequence);
                execfabric::v1::AcquireTaskResponse assignment;
                grpc::ClientContext context;
                context.set_deadline(Clock::now() + std::chrono::seconds(2));
                const auto acquire_status = stub->AcquireTask(&context, request, &assignment);
                if (acquire_status.error_code() == grpc::StatusCode::DEADLINE_EXCEEDED ||
                    acquire_status.error_code() == grpc::StatusCode::UNAVAILABLE) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    continue; // Retry the exact request and retain its ID.
                }
                if (!acquire_status.ok()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    continue;
                }
                if (assignment.has_task()) {
                    {
                        std::lock_guard lock(mutex);
                        running_attempts[{assignment.task_id(), assignment.attempt()}] = {
                            acquisition_session, static_cast<std::uint32_t>(slot)};
                    }
                    if (!executor.submit({assignment.task_id(), assignment.priority(),
                                          assignment.handler_type(), assignment.payload(), assignment.attempt()})) {
                        std::cerr << "Executor rejected assigned task " << assignment.task_id() << '\n';
                        std::lock_guard lock(mutex);
                        running_attempts.erase({assignment.task_id(), assignment.attempt()});
                        continue;
                    }
                    log_event("task_accepted", worker_id, acquisition_session,
                              assignment.task_id(), assignment.attempt());
                }
                execfabric::v1::AcknowledgeAcquisitionRequest ack;
                ack.set_session_id(acquisition_session);
                ack.set_request_id(request_id);
                ack.set_slot_id(static_cast<std::uint32_t>(slot));
                ack.set_sequence(sequence);
                int ack_retries = 0;
                bool acked = false;
                bool session_lost = false;
                while (running.load() || ack_retries < report_attempt_limit) {
                    execfabric::v1::AcknowledgeAcquisitionResponse ack_response;
                    grpc::ClientContext ack_context;
                    ack_context.set_deadline(Clock::now() + std::chrono::seconds(2));
                    const auto ack_status = stub->AcknowledgeAcquisition(&ack_context, ack, &ack_response);
                    if (ack_status.ok() && ack_response.acknowledged()) { acked = true; break; }
                    if (ack_status.error_code() == grpc::StatusCode::UNAUTHENTICATED) { session_lost = true; break; }
                    if (!running.load()) ++ack_retries;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                if (session_lost) continue;
                if (!acked) return;
                ++sequence;
                if (!assignment.has_task()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
    }

    std::thread reporter([&] {
        for (;;) {
            execfabric::v1::ReportCompletionRequest report;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [&] { return !reports.empty() || acquisition_finished; });
                if (reports.empty() && acquisition_finished) return;
                report = reports.front();
            }
            enum class DeliveryState { waiting, acknowledged, rejected, exhausted };
            auto delivery = DeliveryState::waiting;
            int retry = 0;
            int shutdown_attempts = 0;
            while (running.load() || shutdown_attempts < report_attempt_limit) {
                const auto report_status = report_once(*stub, report);
                const auto response = execfabric::classify_completion_report(
                    report_status, report_status.ok());
                if (response == execfabric::CompletionReportResponse::acknowledged) {
                    delivery = DeliveryState::acknowledged;
                    break;
                }
                if (response == execfabric::CompletionReportResponse::permanently_rejected) {
                    delivery = DeliveryState::rejected;
                    log_event("completion_rejected", worker_id, report.session_id(), report.task_id(), report.attempt());
                    std::cerr << "Completion rejected: " << report_status.error_message() << '\n';
                    break;
                }
                retry = std::min(retry + 1, 20);
                if (!running.load()) ++shutdown_attempts;
                std::this_thread::sleep_for(std::chrono::milliseconds(100 * retry));
            }
            if (delivery == DeliveryState::waiting) delivery = DeliveryState::exhausted;
            if (delivery == DeliveryState::acknowledged)
                log_event("completion_report_acknowledged", worker_id, report.session_id(), report.task_id(), report.attempt());
            if (delivery == DeliveryState::exhausted) {
                std::cerr << "Completion delivery exhausted bounded retry attempts for task "
                          << report.task_id() << '\n';
                log_event("completion_delivery_exhausted", worker_id, report.session_id(), report.task_id(), report.attempt());
                report_delivery_failed = true;
            }
            {
                std::lock_guard lock(mutex);
                if (!execfabric::retire_front_completion_report_once(reports, report)) {
                    std::cerr << "Completion report queue head changed unexpectedly for task "
                              << report.task_id() << '\n';
                    report_delivery_failed = true;
                }
            }
        }
    });

    while (running.load()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    for (auto& thread : acquirers) thread.join();
    executor.shutdown();
    {
        std::lock_guard lock(mutex);
        acquisition_finished = true;
    }
    changed.notify_all();
    reporter.join();
    heartbeat_running.store(false);
    heartbeat.join();
    return report_delivery_failed.load() ? 1 : 0;
}

