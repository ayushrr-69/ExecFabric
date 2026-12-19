#include "execfabric/local_executor.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

namespace execfabric {
using namespace std::chrono_literals;

TEST(LocalExecutorTest, RunsConcurrentProducersAndDrainsBeforeShutdownReturns) {
    HandlerRegistry handlers;
    std::mutex mutex;
    std::condition_variable completed_condition;
    std::set<std::uint64_t> completed;
    ASSERT_TRUE(handlers.register_handler("record", [](const std::string& payload) {
        std::this_thread::sleep_for(1ms);
        return payload;
    }));
    LocalExecutor executor(4, handlers, [&](TaskOutcome outcome) {
        std::lock_guard lock(mutex);
        completed.insert(outcome.task_id);
        completed_condition.notify_all();
    });

    std::vector<std::thread> producers;
    for (std::uint64_t producer = 0; producer < 4; ++producer) {
        producers.emplace_back([&, producer] {
            for (std::uint64_t index = 0; index < 25; ++index) {
                const auto id = producer * 25 + index;
                EXPECT_TRUE(executor.submit({id, static_cast<int>(id % 5), "record", "ok"}));
            }
        });
    }
    for (auto& producer : producers) {
        producer.join();
    }
    executor.shutdown();
    EXPECT_EQ(completed.size(), 100);
    EXPECT_FALSE(executor.submit({101, 0, "record", ""}));
}

TEST(LocalExecutorTest, ConvertsHandlerExceptionsToOutcomesAndContinues) {
    HandlerRegistry handlers;
    ASSERT_TRUE(handlers.register_handler("throws", [](const std::string&) -> std::string {
        throw std::runtime_error("expected failure");
    }));
    ASSERT_TRUE(handlers.register_handler("ok", [](const std::string&) { return "done"; }));

    std::mutex mutex;
    std::vector<TaskOutcome> outcomes;
    LocalExecutor executor(1, handlers, [&](TaskOutcome outcome) {
        std::lock_guard lock(mutex);
        outcomes.push_back(std::move(outcome));
    });
    ASSERT_TRUE(executor.submit({1, 2, "throws", ""}));
    ASSERT_TRUE(executor.submit({2, 1, "ok", ""}));
    executor.shutdown();

    ASSERT_EQ(outcomes.size(), 2);
    EXPECT_FALSE(outcomes[0].succeeded);
    EXPECT_EQ(outcomes[0].error, "expected failure");
    EXPECT_TRUE(outcomes[1].succeeded);
    EXPECT_EQ(outcomes[1].result, "done");
}

TEST(LocalExecutorTest, NeverExceedsConfiguredConcurrency) {
    HandlerRegistry handlers;
    std::atomic<int> active{};
    std::atomic<int> maximum{};
    ASSERT_TRUE(handlers.register_handler("measure", [&](const std::string&) {
        const int current = ++active;
        int observed = maximum.load();
        while (observed < current && !maximum.compare_exchange_weak(observed, current)) {
        }
        std::this_thread::sleep_for(2ms);
        --active;
        return std::string("done");
    }));
    LocalExecutor executor(3, handlers);
    for (int index = 0; index < 60; ++index) {
        ASSERT_TRUE(executor.submit({static_cast<std::uint64_t>(index), 0, "measure", ""}));
    }
    executor.shutdown();
    EXPECT_GT(maximum.load(), 1);
    EXPECT_LE(maximum.load(), 3);
}

}  // namespace execfabric
