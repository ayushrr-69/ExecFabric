#include "execfabric/local_executor.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

namespace execfabric {
using namespace std::chrono_literals;

TEST(LocalExecutorTest, RejectsZeroWorkersAndTemporaryRegistry) {
    static_assert(!std::is_constructible_v<LocalExecutor, std::size_t, HandlerRegistry&&,
                                           LocalExecutor::Completion>);
    HandlerRegistry handlers;
    EXPECT_THROW(LocalExecutor(0, handlers), std::invalid_argument);
    EXPECT_THROW(ThreadPool(0, [](Task) {}), std::invalid_argument);
}

TEST(LocalExecutorTest, ConcurrentProducersDeliverOneCompletionPerAcceptedTask) {
    HandlerRegistry handlers;
    std::mutex mutex;
    std::set<std::uint64_t> completed;
    ASSERT_TRUE(handlers.register_handler("record", [](const std::string& payload) {
        return payload;
    }));
    LocalExecutor executor(4, handlers, [&](TaskOutcome outcome) {
        std::lock_guard lock(mutex);
        EXPECT_TRUE(completed.insert(outcome.task_id).second);
    });

    std::atomic<int> accepted{};
    std::vector<std::thread> producers;
    for (std::uint64_t producer = 0; producer < 4; ++producer) {
        producers.emplace_back([&, producer] {
            for (std::uint64_t index = 0; index < 25; ++index) {
                const auto id = producer * 25 + index;
                if (executor.submit({id, static_cast<int>(id % 5), "record", "ok"})) {
                    ++accepted;
                }
            }
        });
    }
    for (auto& producer : producers) {
        producer.join();
    }
    executor.shutdown();
    EXPECT_EQ(completed.size(), static_cast<std::size_t>(accepted.load()));
    EXPECT_EQ(accepted.load(), 100);
    EXPECT_FALSE(executor.submit({101, 0, "record", ""}));
}

TEST(LocalExecutorTest, ConcurrentSubmissionsRacingShutdownAreCompletedOnce) {
    HandlerRegistry handlers;
    ASSERT_TRUE(handlers.register_handler("barrier", [](const std::string&) {
        return std::string("done");
    }));
    std::mutex mutex;
    std::set<std::uint64_t> completed;
    LocalExecutor executor(4, handlers, [&](TaskOutcome outcome) {
        std::lock_guard lock(mutex);
        EXPECT_TRUE(completed.insert(outcome.task_id).second);
    });

    constexpr std::size_t producer_count = 4;
    std::barrier start(static_cast<std::ptrdiff_t>(producer_count + 1));
    std::atomic<int> accepted{};
    std::vector<std::thread> producers;
    for (std::size_t producer = 0; producer < producer_count; ++producer) {
        producers.emplace_back([&, producer] {
            start.arrive_and_wait();
            for (std::size_t index = 0; index < 100; ++index) {
                const auto id = producer * 100 + index;
                if (executor.submit({id, 0, "barrier", ""})) {
                    ++accepted;
                }
            }
        });
    }
    start.arrive_and_wait();
    executor.shutdown();
    for (auto& producer : producers) {
        producer.join();
    }
    EXPECT_EQ(completed.size(), static_cast<std::size_t>(accepted.load()));
    EXPECT_LE(accepted.load(), 400);
}

TEST(LocalExecutorTest, HandlerExceptionsBecomeOutcomesAndWorkerContinues) {
    HandlerRegistry handlers;
    ASSERT_TRUE(handlers.register_handler("throws", [](const std::string&) -> std::string {
        throw std::runtime_error("expected failure");
    }));
    ASSERT_TRUE(handlers.register_handler("ok", [](const std::string&) { return "done"; }));

    std::vector<TaskOutcome> outcomes;
    LocalExecutor executor(1, handlers, [&](TaskOutcome outcome) {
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

TEST(LocalExecutorTest, PreservesAttemptIdentityInCompletionOutcome) {
    HandlerRegistry handlers;
    ASSERT_TRUE(handlers.register_handler("ok", [](const std::string&) { return "done"; }));
    std::vector<TaskOutcome> outcomes;
    LocalExecutor executor(1, handlers, [&](TaskOutcome outcome) { outcomes.push_back(std::move(outcome)); });
    ASSERT_TRUE(executor.submit({42, 0, "ok", "payload", 7}));
    executor.shutdown();
    ASSERT_EQ(outcomes.size(), 1);
    EXPECT_EQ(outcomes.front().task_id, 42);
    EXPECT_EQ(outcomes.front().attempt, 7);
}

TEST(LocalExecutorTest, CompletionCallbackFailureIsObservableAndWorkerContinues) {
    HandlerRegistry handlers;
    ASSERT_TRUE(handlers.register_handler("ok", [](const std::string&) { return "done"; }));
    std::atomic<int> callbacks{};
    LocalExecutor executor(1, handlers, [&](TaskOutcome) {
        if (++callbacks == 1) {
            throw std::runtime_error("callback failure");
        }
    });
    ASSERT_TRUE(executor.submit({1, 2, "ok", ""}));
    ASSERT_TRUE(executor.submit({2, 1, "ok", ""}));
    executor.shutdown();
    EXPECT_EQ(callbacks.load(), 2);
    EXPECT_EQ(executor.completion_failures(), 1);
}

TEST(LocalExecutorTest, ConcurrentExternalShutdownCallsAreSafeAndDrainWork) {
    HandlerRegistry handlers;
    std::atomic<int> completions{};
    ASSERT_TRUE(handlers.register_handler("ok", [](const std::string&) { return "done"; }));
    LocalExecutor executor(2, handlers, [&](TaskOutcome) { ++completions; });
    for (std::uint64_t id = 0; id < 20; ++id) {
        ASSERT_TRUE(executor.submit({id, 0, "ok", ""}));
    }
    std::barrier start(3);
    std::thread first([&] { start.arrive_and_wait(); executor.shutdown(); });
    std::thread second([&] { start.arrive_and_wait(); executor.shutdown(); });
    start.arrive_and_wait();
    first.join();
    second.join();
    EXPECT_EQ(completions.load(), 20);
}

TEST(LocalExecutorTest, ShutdownFromWorkerIsRejectedAndWorkerCanFinish) {
    HandlerRegistry handlers;
    LocalExecutor* executor_pointer = nullptr;
    std::mutex mutex;
    std::condition_variable condition;
    bool rejected{};
    ASSERT_TRUE(handlers.register_handler("shutdown", [&](const std::string&) {
        EXPECT_THROW(executor_pointer->shutdown(), std::logic_error);
        return std::string("finished");
    }));
    LocalExecutor executor(1, handlers, [&](TaskOutcome outcome) {
        std::lock_guard lock(mutex);
        rejected = outcome.succeeded && outcome.result == "finished";
        condition.notify_one();
    });
    executor_pointer = &executor;
    ASSERT_TRUE(executor.submit({1, 0, "shutdown", ""}));
    executor.shutdown();
    std::lock_guard lock(mutex);
    EXPECT_TRUE(rejected);
}

TEST(LocalExecutorTest, NeverExceedsConfiguredConcurrency) {
    HandlerRegistry handlers;
    constexpr int worker_count = 3;
    std::barrier handler_start(worker_count);
    std::atomic<int> active{};
    std::atomic<int> maximum{};
    ASSERT_TRUE(handlers.register_handler("measure", [&](const std::string&) {
        const int current = ++active;
        int observed = maximum.load();
        while (observed < current && !maximum.compare_exchange_weak(observed, current)) {
        }
        handler_start.arrive_and_wait();
        --active;
        return std::string("done");
    }));
    LocalExecutor executor(worker_count, handlers);
    for (int index = 0; index < worker_count; ++index) {
        ASSERT_TRUE(executor.submit({static_cast<std::uint64_t>(index), 0, "measure", ""}));
    }
    executor.shutdown();
    EXPECT_EQ(maximum.load(), worker_count);
}

}  // namespace execfabric
