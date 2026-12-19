#include "execfabric/local_executor.hpp"

#include <iostream>
#include <mutex>
#include <string>

int main() {
    execfabric::HandlerRegistry handlers;
    handlers.register_handler("uppercase", [](const std::string& input) {
        std::string result = input;
        for (char& character : result) {
            if (character >= 'a' && character <= 'z') {
                character = static_cast<char>(character - 'a' + 'A');
            }
        }
        return result;
    });

    std::mutex output_mutex;
    execfabric::LocalExecutor executor(2, handlers, [&output_mutex](execfabric::TaskOutcome outcome) {
        std::lock_guard lock(output_mutex);
        if (outcome.succeeded) {
            std::cout << "task " << outcome.task_id << " result: " << outcome.result << '\n';
        } else {
            std::cout << "task " << outcome.task_id << " failed: " << outcome.error << '\n';
        }
    });

    executor.submit({1, 1, "uppercase", "hello"});
    executor.submit({2, 5, "uppercase", "execfabric"});
    executor.submit({3, 2, "missing", "payload"});
    executor.shutdown();
}
