#include "execfabric/coordinator_service.hpp"

#include <grpcpp/grpcpp.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <syncstream>
#include <thread>

namespace {
std::atomic<bool> running{true};
void stop(int) { running.store(false); }
}

int main(int argc, char** argv) {
    const std::string address = argc > 1 ? argv[1] : "127.0.0.1:50051";
    const std::string database = argc > 2 ? argv[2] : "execfabric.db";
    const auto lease_ms = argc > 3 ? std::stoll(argv[3]) : 10000LL;
    execfabric::CoordinatorService service(database, std::chrono::milliseconds(lease_ms));
    grpc::ServerBuilder builder;
    builder.AddListeningPort(address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);
    auto server = builder.BuildAndStart();
    if (!server) {
        std::cerr << "Could not start coordinator at " << address << '\n';
        return 1;
    }
    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    std::osyncstream(std::clog) << "event=coordinator_started address=" << address
                               << " database=" << database << '\n' << std::flush;
    std::thread expiry([&] {
        while (running.load()) {
            const auto status = service.ExpireLeases();
            if (!status.ok())
                std::osyncstream(std::cerr) << "event=lease_sweep_failed error=" << status.error_message() << '\n' << std::flush;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    while (running.load()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    server->Shutdown();
    expiry.join();
    server->Wait();
    return 0;
}

