#include "execfabric/coordinator_service.hpp"

#include <grpcpp/grpcpp.h>

#include <iostream>
#include <string>

int main(int argc, char** argv) {
    const std::string address = argc > 1 ? argv[1] : "127.0.0.1:50051";
    execfabric::CoordinatorService service;
    grpc::ServerBuilder builder;
    builder.AddListeningPort(address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);
    auto server = builder.BuildAndStart();
    if (!server) {
        std::cerr << "Could not start coordinator at " << address << '\n';
        return 1;
    }
    std::cout << "Coordinator listening at " << address << std::endl;
    server->Wait();
}
