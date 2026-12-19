#include "execfabric/coordinator_service.hpp"

#include <gtest/gtest.h>

#include <thread>
#include <unordered_set>
#include <vector>

namespace execfabric {

TEST(CoordinatorServiceTest, ConcurrentClaimsAreUniqueAndRespectWorkerCapacity) {
    CoordinatorService service;
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker");
    registration.set_capacity(2);
    registration.set_process_instance_id("worker-process");
    v1::RegisterWorkerResponse registered;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &registered).ok());

    for (int index = 0; index < 3; ++index) {
        v1::SubmitTaskRequest submit;
        submit.set_handler_type("echo");
        submit.set_payload(std::to_string(index));
        v1::SubmitTaskResponse submitted;
        ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &submitted).ok());
    }

    std::vector<v1::AcquireTaskResponse> assignments(3);
    std::vector<grpc::Status> statuses(3);
    std::vector<std::thread> threads;
    for (std::size_t index = 0; index < assignments.size(); ++index) {
        threads.emplace_back([&, index] {
            v1::AcquireTaskRequest request;
            request.set_session_id(registered.session_id());
            request.set_request_id("claim-" + std::to_string(index));
            request.set_slot_id(static_cast<std::uint32_t>(index));
            request.set_sequence(1);
            statuses[index] = service.AcquireTask(nullptr, &request, &assignments[index]);
        });
    }
    for (auto& thread : threads) thread.join();

    std::unordered_set<std::uint64_t> task_ids;
    std::size_t grants{};
    for (std::size_t index = 0; index < assignments.size(); ++index) {
        if (statuses[index].ok() && assignments[index].has_task()) {
            ++grants;
            task_ids.insert(assignments[index].task_id());
        }
    }
    EXPECT_EQ(grants, 2);
    EXPECT_EQ(task_ids.size(), grants);
}

TEST(CoordinatorServiceTest, CompletionIsIdempotentAndStaleReportIsRejected) {
    CoordinatorService service;
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker");
    registration.set_capacity(1);
    registration.set_process_instance_id("worker-process");
    v1::RegisterWorkerResponse registered;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &registered).ok());

    v1::SubmitTaskRequest submit;
    submit.set_handler_type("echo");
    v1::SubmitTaskResponse submitted;
    ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &submitted).ok());
    v1::AcquireTaskRequest acquire;
    acquire.set_session_id(registered.session_id());
    acquire.set_request_id("one");
    acquire.set_slot_id(0);
    acquire.set_sequence(1);
    v1::AcquireTaskResponse assignment;
    ASSERT_TRUE(service.AcquireTask(nullptr, &acquire, &assignment).ok());

    v1::ReportCompletionRequest completion;
    completion.set_session_id(registered.session_id());
    completion.set_task_id(assignment.task_id());
    completion.set_attempt(assignment.attempt());
    completion.set_succeeded(true);
    completion.set_result("result");
    v1::ReportCompletionResponse first;
    ASSERT_TRUE(service.ReportCompletion(nullptr, &completion, &first).ok());
    EXPECT_TRUE(first.accepted());
    EXPECT_FALSE(first.duplicate());

    v1::ReportCompletionResponse duplicate;
    ASSERT_TRUE(service.ReportCompletion(nullptr, &completion, &duplicate).ok());
    EXPECT_TRUE(duplicate.duplicate());

    completion.set_result("different");
    v1::ReportCompletionResponse conflicting;
    EXPECT_EQ(service.ReportCompletion(nullptr, &completion, &conflicting).error_code(),
              grpc::StatusCode::FAILED_PRECONDITION);

    v1::GetTaskRequest query;
    query.set_task_id(assignment.task_id());
    v1::GetTaskResponse state;
    ASSERT_TRUE(service.GetTask(nullptr, &query, &state).ok());
    EXPECT_EQ(state.state(), v1::SUCCEEDED);
    EXPECT_EQ(state.result(), "result");
    completion.set_attempt(completion.attempt() + 1);
    v1::ReportCompletionResponse stale_attempt;
    EXPECT_EQ(service.ReportCompletion(nullptr, &completion, &stale_attempt).error_code(),
              grpc::StatusCode::FAILED_PRECONDITION);
}

TEST(CoordinatorServiceTest, RepeatedAcquireRequestReplaysSameAssignment) {
    CoordinatorService service;
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker");
    registration.set_capacity(1);
    registration.set_process_instance_id("worker-process");
    v1::RegisterWorkerResponse registered;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &registered).ok());
    v1::SubmitTaskRequest submit;
    submit.set_handler_type("echo");
    v1::SubmitTaskResponse submitted;
    ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &submitted).ok());
    v1::SubmitTaskResponse second_submitted;
    ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &second_submitted).ok());

    v1::AcquireTaskRequest request;
    request.set_session_id(registered.session_id());
    request.set_request_id("stable-request");
    request.set_slot_id(0);
    request.set_sequence(1);
    v1::AcquireTaskResponse first;
    ASSERT_TRUE(service.AcquireTask(nullptr, &request, &first).ok());
    v1::AcquireTaskResponse retry;
    ASSERT_TRUE(service.AcquireTask(nullptr, &request, &retry).ok());
    EXPECT_TRUE(first.has_task());
    EXPECT_EQ(first.task_id(), retry.task_id());
    EXPECT_EQ(first.attempt(), retry.attempt());

    v1::AcknowledgeAcquisitionRequest ack;
    ack.set_session_id(registered.session_id());
    ack.set_request_id("stable-request");
    ack.set_slot_id(0);
    ack.set_sequence(1);
    v1::AcknowledgeAcquisitionResponse ack_response;
    ASSERT_TRUE(service.AcknowledgeAcquisition(nullptr, &ack, &ack_response).ok());
    EXPECT_TRUE(ack_response.acknowledged());
    EXPECT_FALSE(ack_response.duplicate());

    v1::AcquireTaskResponse late_retry;
    ASSERT_TRUE(service.AcquireTask(nullptr, &request, &late_retry).ok());
    EXPECT_FALSE(late_retry.has_task());

    v1::AcknowledgeAcquisitionRequest unknown_ack;
    unknown_ack.set_session_id(registered.session_id());
    unknown_ack.set_request_id("unknown");
    unknown_ack.set_slot_id(0);
    unknown_ack.set_sequence(9);
    v1::AcknowledgeAcquisitionResponse unknown_response;
    EXPECT_EQ(service.AcknowledgeAcquisition(nullptr, &unknown_ack, &unknown_response).error_code(),
              grpc::StatusCode::NOT_FOUND);
    EXPECT_TRUE(service.AcknowledgeAcquisition(nullptr, &ack, &ack_response).ok());
    EXPECT_TRUE(ack_response.duplicate());

    v1::AcquireTaskRequest new_request;
    new_request.set_session_id(registered.session_id());
    new_request.set_request_id("next-request");
    new_request.set_slot_id(0);
    new_request.set_sequence(2);
    v1::AcquireTaskResponse blocked;
    EXPECT_EQ(service.AcquireTask(nullptr, &new_request, &blocked).error_code(),
              grpc::StatusCode::RESOURCE_EXHAUSTED);
    v1::GetTaskRequest queued_query;
    queued_query.set_task_id(second_submitted.task_id());
    v1::GetTaskResponse queued_state;
    ASSERT_TRUE(service.GetTask(nullptr, &queued_query, &queued_state).ok());
    EXPECT_EQ(queued_state.state(), v1::QUEUED);
}

TEST(CoordinatorServiceTest, WorkerRegistrationIsIdempotentForProcessInstance) {
    CoordinatorService service;
    v1::RegisterWorkerRequest request;
    request.set_worker_id("worker");
    request.set_capacity(2);
    request.set_process_instance_id("stable-process");
    v1::RegisterWorkerResponse first;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &request, &first).ok());
    v1::RegisterWorkerResponse retry;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &request, &retry).ok());
    EXPECT_EQ(first.session_id(), retry.session_id());
    request.set_capacity(3);
    v1::RegisterWorkerResponse mismatch;
    EXPECT_EQ(service.RegisterWorker(nullptr, &request, &mismatch).error_code(),
              grpc::StatusCode::ALREADY_EXISTS);
}

}  // namespace execfabric
