#pragma once

#include "execfabric.grpc.pb.h"

#include <deque>

namespace execfabric {

enum class CompletionReportResponse {
    acknowledged,
    permanently_rejected,
    retryable
};

inline CompletionReportResponse classify_completion_report(
    const grpc::Status& status, bool accepted) noexcept {
    if (status.ok()) return accepted ? CompletionReportResponse::acknowledged
                                    : CompletionReportResponse::permanently_rejected;
    if (status.error_code() == grpc::StatusCode::FAILED_PRECONDITION ||
        status.error_code() == grpc::StatusCode::NOT_FOUND) {
        return CompletionReportResponse::permanently_rejected;
    }
    return CompletionReportResponse::retryable;
}

// The caller must hold the mutex protecting the queue. Only the matching head
// report may be retired, so one failed report cannot discard its successor.
inline bool retire_front_completion_report_once(
    std::deque<v1::ReportCompletionRequest>& reports,
    const v1::ReportCompletionRequest& expected) {
    if (reports.empty()) return false;
    const auto& front = reports.front();
    if (front.task_id() != expected.task_id() ||
        front.attempt() != expected.attempt() ||
        front.session_id() != expected.session_id()) {
        return false;
    }
    reports.pop_front();
    return true;
}

}  // namespace execfabric
