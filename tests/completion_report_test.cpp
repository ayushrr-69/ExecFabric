#include "execfabric/completion_report_queue.hpp"

#include <gtest/gtest.h>

#include <deque>
#include <cstdint>
#include <string>

namespace {
using execfabric::v1::ReportCompletionRequest;

ReportCompletionRequest report(std::uint64_t id) {
    ReportCompletionRequest value;
    value.set_task_id(id);
    value.set_session_id("session");
    value.set_attempt(1);
    value.set_succeeded(true);
    value.set_result("result-" + std::to_string(id));
    return value;
}
}

TEST(CompletionReportTest, PermanentRejectionRetiresOnlyTheRejectedHead) {
    std::deque<ReportCompletionRequest> pending{report(1), report(2)};
    const auto response = execfabric::classify_completion_report(
        {grpc::StatusCode::FAILED_PRECONDITION, "stale completion"}, false);

    ASSERT_EQ(response, execfabric::CompletionReportResponse::permanently_rejected);
    ASSERT_TRUE(execfabric::retire_front_completion_report_once(pending, pending.front()));
    ASSERT_EQ(pending.size(), 1U);
    EXPECT_EQ(pending.front().task_id(), 2U);
    EXPECT_FALSE(execfabric::retire_front_completion_report_once(pending, report(1)));
    EXPECT_EQ(pending.size(), 1U);
}

TEST(CompletionReportTest, DeliveryExhaustionIsRetryableUntilTheBoundThenRetiresOneHead) {
    std::deque<ReportCompletionRequest> pending{report(1), report(2)};
    const auto response = execfabric::classify_completion_report(
        {grpc::StatusCode::UNAVAILABLE, "coordinator unavailable"}, false);
    ASSERT_EQ(response, execfabric::CompletionReportResponse::retryable);

    const auto exhausted = pending.front();
    ASSERT_TRUE(execfabric::retire_front_completion_report_once(pending, exhausted));
    ASSERT_EQ(pending.size(), 1U);
    EXPECT_EQ(pending.front().task_id(), 2U);
}

TEST(CompletionReportTest, AcceptedResponseRequiresExplicitAcceptanceFlag) {
    EXPECT_EQ(execfabric::classify_completion_report(grpc::Status::OK, true),
              execfabric::CompletionReportResponse::acknowledged);
    EXPECT_EQ(execfabric::classify_completion_report(grpc::Status::OK, false),
              execfabric::CompletionReportResponse::permanently_rejected);
}
