#include "execfabric/coordinator_service.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <sqlite3.h>
#include <thread>
#include <unordered_set>
#include <vector>

namespace execfabric {

namespace {
std::string temporary_database() {
    return (std::filesystem::temp_directory_path() /
        ("execfabric-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db")).string();
}
}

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

TEST(CoordinatorServiceTest, TasksAndTerminalResultsSurviveCoordinatorRestart) {
    const auto path = temporary_database();
    std::uint64_t completed_id{};
    std::uint64_t interrupted_id{};
    v1::ReportCompletionRequest accepted_completion;
    {
        CoordinatorService service(path);
        v1::SubmitTaskRequest submit;
        submit.set_handler_type("echo");
        v1::SubmitTaskResponse completed;
        ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &completed).ok());
        completed_id = completed.task_id();
        v1::RegisterWorkerRequest registration;
        registration.set_worker_id("worker"); registration.set_capacity(1); registration.set_process_instance_id("p1");
        v1::RegisterWorkerResponse registered;
        ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &registered).ok());
        v1::AcquireTaskRequest acquire;
        acquire.set_session_id(registered.session_id()); acquire.set_request_id("r1"); acquire.set_sequence(1);
        v1::AcquireTaskResponse assignment;
        ASSERT_TRUE(service.AcquireTask(nullptr, &acquire, &assignment).ok());
        v1::ReportCompletionRequest completion;
        completion.set_session_id(registered.session_id()); completion.set_task_id(assignment.task_id());
        completion.set_attempt(assignment.attempt()); completion.set_succeeded(true); completion.set_result("durable");
        v1::ReportCompletionResponse response;
        ASSERT_TRUE(service.ReportCompletion(nullptr, &completion, &response).ok());
        accepted_completion = completion;
        interrupted_id = assignment.task_id();
        v1::SubmitTaskResponse queued;
        ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &queued).ok());
        interrupted_id = queued.task_id();
    }
    {
        CoordinatorService recovered(path);
        for (const auto id : {completed_id, interrupted_id}) {
            v1::GetTaskRequest request; request.set_task_id(id);
            v1::GetTaskResponse result;
            ASSERT_TRUE(recovered.GetTask(nullptr, &request, &result).ok());
            ASSERT_TRUE(result.found());
            if (id == completed_id) { EXPECT_EQ(result.state(), v1::SUCCEEDED); EXPECT_EQ(result.result(), "durable"); }
            else EXPECT_EQ(result.state(), v1::QUEUED);
        }
        v1::ReportCompletionResponse duplicate;
        ASSERT_TRUE(recovered.ReportCompletion(nullptr, &accepted_completion, &duplicate).ok());
        EXPECT_TRUE(duplicate.accepted());
        EXPECT_TRUE(duplicate.duplicate());
    }
    std::filesystem::remove(path);
}

TEST(CoordinatorServiceTest, ExpiredLeaseRequeuesAndRejectsOldAttemptBeforeSweep) {
    const auto path = temporary_database();
    CoordinatorService service(path, std::chrono::milliseconds(40));
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker-a"); registration.set_capacity(1); registration.set_process_instance_id("a");
    v1::RegisterWorkerResponse first_worker;
    ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &first_worker).ok());
    v1::SubmitTaskRequest submit; submit.set_handler_type("echo"); submit.set_attempt_limit(2);
    v1::SubmitTaskResponse submitted; ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &submitted).ok());
    v1::AcquireTaskRequest first; first.set_session_id(first_worker.session_id()); first.set_request_id("first"); first.set_sequence(1);
    v1::AcquireTaskResponse old_assignment; ASSERT_TRUE(service.AcquireTask(nullptr, &first, &old_assignment).ok());
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    v1::ReportCompletionRequest old_report; old_report.set_session_id(first_worker.session_id());
    old_report.set_task_id(submitted.task_id()); old_report.set_attempt(old_assignment.attempt());
    old_report.set_succeeded(true); old_report.set_result("stale");
    v1::ReportCompletionResponse rejected;
    EXPECT_EQ(service.ReportCompletion(nullptr, &old_report, &rejected).error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    registration.set_worker_id("worker-b"); registration.set_process_instance_id("b");
    v1::RegisterWorkerResponse second_worker; ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &second_worker).ok());
    v1::AcquireTaskRequest second; second.set_session_id(second_worker.session_id()); second.set_request_id("second"); second.set_sequence(1);
    v1::AcquireTaskResponse current; ASSERT_TRUE(service.AcquireTask(nullptr, &second, &current).ok());
    ASSERT_TRUE(current.has_task()); EXPECT_EQ(current.task_id(), submitted.task_id()); EXPECT_EQ(current.attempt(), 2);
    v1::ReportCompletionResponse stale_again;
    EXPECT_EQ(service.ReportCompletion(nullptr, &old_report, &stale_again).error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    v1::GetTaskRequest query; query.set_task_id(submitted.task_id()); v1::GetTaskResponse state;
    ASSERT_TRUE(service.GetTask(nullptr, &query, &state).ok()); EXPECT_EQ(state.state(), v1::ASSIGNED);
    EXPECT_NE(state.result(), "stale");
    std::filesystem::remove(path);
}

TEST(CoordinatorServiceTest, LeaseExpiryEnforcesAttemptLimit) {
    CoordinatorService service(temporary_database(), std::chrono::milliseconds(30));
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker"); registration.set_capacity(1); registration.set_process_instance_id("p");
    v1::RegisterWorkerResponse worker; ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &worker).ok());
    v1::SubmitTaskRequest submit; submit.set_handler_type("echo"); submit.set_attempt_limit(1);
    v1::SubmitTaskResponse task; ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &task).ok());
    v1::AcquireTaskRequest acquire; acquire.set_session_id(worker.session_id()); acquire.set_request_id("r"); acquire.set_sequence(1);
    v1::AcquireTaskResponse assignment; ASSERT_TRUE(service.AcquireTask(nullptr, &acquire, &assignment).ok());
    std::this_thread::sleep_for(std::chrono::milliseconds(50)); service.ExpireLeases();
    v1::GetTaskRequest query; query.set_task_id(task.task_id()); v1::GetTaskResponse state;
    ASSERT_TRUE(service.GetTask(nullptr, &query, &state).ok()); EXPECT_EQ(state.state(), v1::FAILED);
}

TEST(CoordinatorServiceTest, FailedDatabaseWriteDoesNotReportSubmissionSuccess) {
    const auto path = temporary_database();
    CoordinatorService service(path);
    sqlite3* database{};
    ASSERT_EQ(sqlite3_open(path.c_str(), &database), SQLITE_OK);
    char* error{};
    ASSERT_EQ(sqlite3_exec(database,
        "CREATE TRIGGER reject_tasks BEFORE INSERT ON tasks BEGIN SELECT RAISE(FAIL,'injected write failure'); END;",
        nullptr, nullptr, &error), SQLITE_OK) << (error ? error : "");
    sqlite3_free(error);
    sqlite3_close(database);
    v1::SubmitTaskRequest submit; submit.set_handler_type("echo");
    v1::SubmitTaskResponse response;
    EXPECT_EQ(service.SubmitTask(nullptr, &submit, &response).error_code(), grpc::StatusCode::INTERNAL);
    EXPECT_EQ(response.task_id(), 0);
    std::filesystem::remove(path);
}

TEST(CoordinatorServiceTest, FailedClaimTransactionDoesNotAcknowledgeAnAssignment) {
    const auto path = temporary_database();
    CoordinatorService service(path);
    v1::SubmitTaskRequest submit; submit.set_handler_type("echo");
    v1::SubmitTaskResponse task; ASSERT_TRUE(service.SubmitTask(nullptr, &submit, &task).ok());
    sqlite3* database{};
    ASSERT_EQ(sqlite3_open(path.c_str(), &database), SQLITE_OK);
    char* error{};
    ASSERT_EQ(sqlite3_exec(database,
        "CREATE TRIGGER reject_assignment BEFORE UPDATE OF state ON tasks WHEN NEW.state=2 BEGIN SELECT RAISE(FAIL,'injected claim failure'); END;",
        nullptr, nullptr, &error), SQLITE_OK) << (error ? error : "");
    sqlite3_free(error);
    sqlite3_close(database);
    v1::RegisterWorkerRequest registration;
    registration.set_worker_id("worker"); registration.set_capacity(1); registration.set_process_instance_id("process");
    v1::RegisterWorkerResponse worker; ASSERT_TRUE(service.RegisterWorker(nullptr, &registration, &worker).ok());
    v1::AcquireTaskRequest acquire; acquire.set_session_id(worker.session_id()); acquire.set_request_id("claim"); acquire.set_sequence(1);
    v1::AcquireTaskResponse assignment;
    EXPECT_EQ(service.AcquireTask(nullptr, &acquire, &assignment).error_code(), grpc::StatusCode::INTERNAL);
    EXPECT_FALSE(assignment.has_task());
    v1::GetTaskRequest query; query.set_task_id(task.task_id()); v1::GetTaskResponse state;
    ASSERT_TRUE(service.GetTask(nullptr, &query, &state).ok()); EXPECT_EQ(state.state(), v1::QUEUED);
}

}  // namespace execfabric
