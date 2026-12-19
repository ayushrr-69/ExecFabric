#include "execfabric/coordinator_service.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <syncstream>
#include <optional>
#include <tuple>
#include <utility>

namespace execfabric {
namespace {
std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

bool execute(sqlite3* db, const char* sql) {
    return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

class Statement {
public:
    Statement(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &statement_, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db));
    }
    ~Statement() { sqlite3_finalize(statement_); }
    sqlite3_stmt* get() const { return statement_; }
private:
    sqlite3_stmt* statement_{};
};

void bind_text(sqlite3_stmt* statement, int index, const std::string& value) {
    sqlite3_bind_text(statement, index, value.c_str(), -1, SQLITE_TRANSIENT);
}

std::string column_text(sqlite3_stmt* statement, int column) {
    const auto* value = sqlite3_column_text(statement, column);
    return value ? reinterpret_cast<const char*>(value) : "";
}

grpc::Status database_error(sqlite3* db) {
    return {grpc::StatusCode::INTERNAL, sqlite3_errmsg(db)};
}

void log_event(const std::string& event, std::uint64_t task_id = 0,
               std::uint64_t attempt = 0, const std::string& worker_id = {},
               const std::string& session_id = {}, std::optional<int> priority = std::nullopt) {
    std::osyncstream log(std::clog);
    log << "event=" << event;
    if (task_id) log << " task_id=" << task_id;
    if (attempt) log << " attempt=" << attempt;
    if (!worker_id.empty()) log << " worker_id=" << worker_id;
    if (!session_id.empty()) log << " session_id=" << session_id;
    if (priority) log << " priority=" << *priority;
    log << '\n' << std::flush;
}
}

CoordinatorService::CoordinatorService(const std::string& database_path,
                                       std::chrono::milliseconds lease_duration,
                                       std::function<std::int64_t()> clock)
    : lease_duration_(lease_duration),
      clock_(clock ? std::move(clock) : std::function<std::int64_t()>(now_ms)) {
    if (lease_duration_.count() <= 0) throw std::invalid_argument("lease duration must be positive");
    if (sqlite3_open_v2(database_path.c_str(), &database_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string message = database_ ? sqlite3_errmsg(database_) : "could not open database";
        if (database_) sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(message);
    }
    sqlite3_busy_timeout(database_, 3000);
    const char* schema =
        "CREATE TABLE IF NOT EXISTS tasks("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,handler_type TEXT NOT NULL,payload TEXT NOT NULL,"
        "priority INTEGER NOT NULL,enqueue_seq INTEGER NOT NULL,state INTEGER NOT NULL,"
        "attempt INTEGER NOT NULL DEFAULT 0,attempt_limit INTEGER NOT NULL,worker_id TEXT,session_id TEXT,"
        "lease_deadline_ms INTEGER,created_ms INTEGER NOT NULL,updated_ms INTEGER NOT NULL,"
        "result TEXT NOT NULL DEFAULT '',error TEXT NOT NULL DEFAULT '',"
        "receipt_session TEXT,receipt_attempt INTEGER,receipt_succeeded INTEGER,receipt_result TEXT,receipt_error TEXT);"
        "CREATE TABLE IF NOT EXISTS coordinator_meta(key TEXT PRIMARY KEY,value INTEGER NOT NULL);"
        "INSERT OR IGNORE INTO coordinator_meta(key,value) VALUES('epoch',0);"
        "CREATE TABLE IF NOT EXISTS coordinator_counters(key TEXT PRIMARY KEY,value INTEGER NOT NULL);"
        "INSERT OR IGNORE INTO coordinator_counters(key,value) VALUES('lease_expirations',0),('restart_recoveries',0);"
        "CREATE TABLE IF NOT EXISTS completion_receipts("
        "task_id INTEGER NOT NULL,session_id TEXT NOT NULL,attempt INTEGER NOT NULL,succeeded INTEGER NOT NULL,"
        "result TEXT NOT NULL,error TEXT NOT NULL,PRIMARY KEY(task_id,session_id,attempt));"
        "CREATE INDEX IF NOT EXISTS tasks_ready_order ON tasks(state,priority DESC,enqueue_seq ASC);"
        "CREATE INDEX IF NOT EXISTS tasks_lease_expiry ON tasks(state,lease_deadline_ms);";
    if (!execute(database_, schema) || !execute(database_, "BEGIN IMMEDIATE")) {
        const std::string message = sqlite3_errmsg(database_);
        sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(message);
    }
    try {
        const char* recover =
            "UPDATE tasks SET state=CASE WHEN attempt<attempt_limit THEN 1 ELSE 4 END,"
            "error=CASE WHEN attempt<attempt_limit THEN error ELSE 'attempt limit exhausted during coordinator restart' END,"
            "worker_id=NULL,session_id=NULL,lease_deadline_ms=NULL,updated_ms=strftime('%s','now')*1000 "
            "WHERE state=2";
        if (!execute(database_, recover)) throw std::runtime_error(sqlite3_errmsg(database_));
        const auto recovered = sqlite3_changes(database_);
        Statement recovery_counter(database_, "UPDATE coordinator_counters SET value=value+? WHERE key='restart_recoveries'");
        sqlite3_bind_int64(recovery_counter.get(), 1, recovered);
        if (sqlite3_step(recovery_counter.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        if (!execute(database_, "UPDATE coordinator_meta SET value=value+1 WHERE key='epoch'"))
            throw std::runtime_error(sqlite3_errmsg(database_));
        Statement epoch(database_, "SELECT value FROM coordinator_meta WHERE key='epoch'");
        if (sqlite3_step(epoch.get()) != SQLITE_ROW) throw std::runtime_error(sqlite3_errmsg(database_));
        coordinator_epoch_ = static_cast<std::uint64_t>(sqlite3_column_int64(epoch.get(), 0));
        sqlite3_reset(epoch.get());
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        if (recovered > 0) {
            std::osyncstream(std::clog) << "event=coordinator_recovered assignments=" << recovered << '\n' << std::flush;
        }
    } catch (const std::exception& error) {
        execute(database_, "ROLLBACK");
        const std::string message = error.what();
        sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(message);
    }
}

CoordinatorService::~CoordinatorService() {
    if (database_) sqlite3_close(database_);
}

grpc::Status CoordinatorService::SubmitTask(grpc::ServerContext*, const v1::SubmitTaskRequest* request,
                                             v1::SubmitTaskResponse* response) {
    const auto limit = request->attempt_limit() == 0 ? 3 : request->attempt_limit();
    if (request->handler_type().empty() || request->payload().size() > 65536 || limit > 100)
        return {grpc::StatusCode::INVALID_ARGUMENT, "invalid handler, payload size, or attempt limit"};
    std::lock_guard lock(mutex_);
    if (!execute(database_, "BEGIN IMMEDIATE")) return database_error(database_);
    try {
        Statement statement(database_, "INSERT INTO tasks(handler_type,payload,priority,enqueue_seq,state,attempt,attempt_limit,created_ms,updated_ms) VALUES(?,?,?,0,1,0,?,?,?)");
        const auto timestamp = clock_();
        bind_text(statement.get(), 1, request->handler_type());
        bind_text(statement.get(), 2, request->payload());
        sqlite3_bind_int(statement.get(), 3, request->priority());
        sqlite3_bind_int(statement.get(), 4, static_cast<int>(limit));
        sqlite3_bind_int64(statement.get(), 5, timestamp);
        sqlite3_bind_int64(statement.get(), 6, timestamp);
        if (sqlite3_step(statement.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        const auto id = sqlite3_last_insert_rowid(database_);
        Statement sequence(database_, "UPDATE tasks SET enqueue_seq=id WHERE id=?");
        sqlite3_bind_int64(sequence.get(), 1, id);
        if (sqlite3_step(sequence.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        response->set_task_id(static_cast<std::uint64_t>(id));
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        log_event("task_submitted", static_cast<std::uint64_t>(id), 0, {}, {}, request->priority());
        return grpc::Status::OK;
    } catch (...) {
        execute(database_, "ROLLBACK");
        return database_error(database_);
    }
}

grpc::Status CoordinatorService::GetTask(grpc::ServerContext*, const v1::GetTaskRequest* request,
                                          v1::GetTaskResponse* response) {
    std::lock_guard lock(mutex_);
    try {
        Statement statement(database_, "SELECT state,result,error,worker_id,attempt FROM tasks WHERE id=?");
        sqlite3_bind_int64(statement.get(), 1, static_cast<sqlite3_int64>(request->task_id()));
        const int step = sqlite3_step(statement.get());
        if (step == SQLITE_DONE) { response->set_found(false); return grpc::Status::OK; }
        if (step != SQLITE_ROW) return database_error(database_);
        response->set_found(true);
        response->set_task_id(request->task_id());
        response->set_state(static_cast<v1::TaskState>(sqlite3_column_int(statement.get(), 0)));
        response->set_result(column_text(statement.get(), 1));
        response->set_error(column_text(statement.get(), 2));
        response->set_worker_id(column_text(statement.get(), 3));
        response->set_attempt(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 4)));
        return grpc::Status::OK;
    } catch (...) { return database_error(database_); }
}

grpc::Status CoordinatorService::RegisterWorker(grpc::ServerContext*, const v1::RegisterWorkerRequest* request,
                                                 v1::RegisterWorkerResponse* response) {
    if (request->worker_id().empty() || request->capacity() == 0 || request->capacity() > 256 || request->process_instance_id().empty())
        return {grpc::StatusCode::INVALID_ARGUMENT, "worker ID, process instance ID, and capacity 1..256 are required"};
    std::lock_guard lock(mutex_);
    if (const auto existing = process_sessions_.find(request->process_instance_id()); existing != process_sessions_.end()) {
        const auto worker = workers_.find(existing->second);
        if (worker != workers_.end() && std::chrono::steady_clock::now() - worker->second.last_heartbeat <= lease_duration_ * 3) {
            if (worker->second.worker_id != request->worker_id() || worker->second.capacity != request->capacity())
                return {grpc::StatusCode::ALREADY_EXISTS, "process instance was registered with different settings"};
            response->set_session_id(existing->second);
            log_event("worker_registered", 0, 0, request->worker_id(), existing->second);
            return grpc::Status::OK;
        }
        if (worker != workers_.end()) workers_.erase(worker);
        process_sessions_.erase(existing);
    }
    const auto session = "session-" + std::to_string(coordinator_epoch_) + "-" + std::to_string(next_session_id_++);
    workers_.emplace(session, WorkerRecord{request->worker_id(), request->capacity(), 0,
        std::chrono::steady_clock::now(), {}});
    process_sessions_.emplace(request->process_instance_id(), session);
    response->set_session_id(session);
    log_event("worker_registered", 0, 0, request->worker_id(), session);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::AcknowledgeAcquisition(grpc::ServerContext*, const v1::AcknowledgeAcquisitionRequest* request,
                                                         v1::AcknowledgeAcquisitionResponse* response) {
    std::lock_guard lock(mutex_);
    const auto worker = workers_.find(request->session_id());
    if (worker == workers_.end()) return {grpc::StatusCode::UNAUTHENTICATED, "unknown worker session"};
    const auto slot = worker->second.slots.find(request->slot_id());
    if (slot == worker->second.slots.end()) return {grpc::StatusCode::NOT_FOUND, "unknown acquisition slot"};
    auto& state = slot->second;
    if (state.last_ack_sequence == request->sequence() && state.last_ack_request_id == request->request_id()) {
        response->set_acknowledged(true); response->set_duplicate(true); return grpc::Status::OK;
    }
    if (state.pending_request_id != request->request_id() || state.next_sequence != request->sequence())
        return {grpc::StatusCode::NOT_FOUND, "unknown acquisition request"};
    state.last_ack_request_id = state.pending_request_id;
    state.last_ack_sequence = state.next_sequence;
    state.pending_request_id.clear();
    state.pending_response.Clear();
    ++state.next_sequence;
    response->set_acknowledged(true);
    return grpc::Status::OK;
}

grpc::Status CoordinatorService::AcquireTask(grpc::ServerContext*, const v1::AcquireTaskRequest* request,
                                              v1::AcquireTaskResponse* response) {
    if (request->request_id().empty() || request->sequence() == 0)
        return {grpc::StatusCode::INVALID_ARGUMENT, "request ID and positive sequence are required"};
    const auto expiration_status = ExpireLeases();
    if (!expiration_status.ok()) return expiration_status;
    std::lock_guard lock(mutex_);
    auto worker_it = workers_.find(request->session_id());
    if (worker_it == workers_.end()) return {grpc::StatusCode::UNAUTHENTICATED, "unknown worker session"};
    if (std::chrono::steady_clock::now() - worker_it->second.last_heartbeat > lease_duration_ * 3)
        return {grpc::StatusCode::UNAUTHENTICATED, "worker session heartbeat expired"};
    auto& worker = worker_it->second;
    if (request->slot_id() >= worker.capacity) return {grpc::StatusCode::INVALID_ARGUMENT, "slot ID exceeds registered capacity"};
    auto& slot = worker.slots[request->slot_id()];
    if (request->sequence() < slot.next_sequence) { response->Clear(); return grpc::Status::OK; }
    if (request->sequence() != slot.next_sequence) return {grpc::StatusCode::FAILED_PRECONDITION, "acquisition sequence is out of order"};
    if (!slot.pending_request_id.empty()) {
        if (slot.pending_request_id != request->request_id()) return {grpc::StatusCode::FAILED_PRECONDITION, "slot already has an unresolved acquisition"};
        *response = slot.pending_response;
        return grpc::Status::OK;
    }
    if (!execute(database_, "BEGIN IMMEDIATE")) return database_error(database_);
    try {
        const auto timestamp = clock_();
        Statement select(database_, "SELECT id,handler_type,payload,priority,attempt FROM tasks WHERE state=1 AND attempt<attempt_limit ORDER BY priority DESC,enqueue_seq ASC LIMIT 1");
        const int step = sqlite3_step(select.get());
        if (step == SQLITE_ROW && worker.outstanding < worker.capacity) {
            const auto task_id = sqlite3_column_int64(select.get(), 0);
            const auto attempt = sqlite3_column_int64(select.get(), 4) + 1;
            const auto handler_type = column_text(select.get(), 1);
            const auto payload = column_text(select.get(), 2);
            const auto priority = sqlite3_column_int(select.get(), 3);
            sqlite3_reset(select.get());
            Statement update(database_, "UPDATE tasks SET state=2,attempt=?,worker_id=?,session_id=?,lease_deadline_ms=?,updated_ms=? WHERE id=? AND state=1");
            sqlite3_bind_int64(update.get(), 1, attempt); bind_text(update.get(), 2, worker.worker_id); bind_text(update.get(), 3, request->session_id());
            sqlite3_bind_int64(update.get(), 4, timestamp + lease_duration_.count()); sqlite3_bind_int64(update.get(), 5, timestamp); sqlite3_bind_int64(update.get(), 6, task_id);
            if (sqlite3_step(update.get()) != SQLITE_DONE || sqlite3_changes(database_) != 1) throw std::runtime_error(sqlite3_errmsg(database_));
            response->set_has_task(true); response->set_task_id(task_id); response->set_handler_type(handler_type);
            response->set_payload(payload); response->set_priority(priority); response->set_attempt(attempt);
        } else if (step != SQLITE_ROW && step != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        sqlite3_reset(select.get());
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        if (response->has_task()) ++worker.outstanding;
        slot.pending_request_id = request->request_id(); slot.pending_response = *response;
        if (response->has_task())
            log_event("task_assigned", response->task_id(), response->attempt(), worker.worker_id,
                      request->session_id(), response->priority());
        return grpc::Status::OK;
    } catch (...) { execute(database_, "ROLLBACK"); return database_error(database_); }
}

grpc::Status CoordinatorService::ReportCompletion(grpc::ServerContext*, const v1::ReportCompletionRequest* request,
                                                   v1::ReportCompletionResponse* response) {
    std::lock_guard lock(mutex_);
    if (!execute(database_, "BEGIN IMMEDIATE")) return database_error(database_);
    try {
        Statement prior(database_, "SELECT succeeded,result,error FROM completion_receipts WHERE task_id=? AND session_id=? AND attempt=?");
        sqlite3_bind_int64(prior.get(), 1, static_cast<sqlite3_int64>(request->task_id()));
        bind_text(prior.get(), 2, request->session_id());
        sqlite3_bind_int64(prior.get(), 3, request->attempt());
        const int prior_step = sqlite3_step(prior.get());
        if (prior_step == SQLITE_ROW) {
            const bool same = sqlite3_column_int(prior.get(), 0) == request->succeeded() &&
                column_text(prior.get(), 1) == request->result() && column_text(prior.get(), 2) == request->error();
            sqlite3_reset(prior.get());
            if (!same) { execute(database_, "ROLLBACK"); return {grpc::StatusCode::FAILED_PRECONDITION, "completion conflicts with accepted receipt"}; }
            if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
            response->set_accepted(true); response->set_duplicate(true);
            log_event("completion_duplicate", request->task_id(), request->attempt(), {}, request->session_id());
            return grpc::Status::OK;
        }
        if (prior_step != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        Statement select(database_, "SELECT state,session_id,attempt,lease_deadline_ms,attempt_limit FROM tasks WHERE id=?");
        sqlite3_bind_int64(select.get(), 1, static_cast<sqlite3_int64>(request->task_id()));
        if (sqlite3_step(select.get()) != SQLITE_ROW) { execute(database_, "ROLLBACK"); return {grpc::StatusCode::NOT_FOUND, "unknown task"}; }
        const int state = sqlite3_column_int(select.get(), 0);
        const auto session = column_text(select.get(), 1);
        const auto attempt = sqlite3_column_int64(select.get(), 2);
        const auto deadline = sqlite3_column_int64(select.get(), 3);
        const auto attempt_limit = sqlite3_column_int(select.get(), 4);
        sqlite3_reset(select.get());
        const auto report_time = clock_();
        if (state != v1::ASSIGNED || session != request->session_id() || attempt != static_cast<sqlite3_int64>(request->attempt()) || deadline <= report_time) {
            if (state == v1::ASSIGNED && deadline <= report_time) {
                Statement expire(database_, "UPDATE tasks SET state=CASE WHEN attempt<attempt_limit THEN 1 ELSE 4 END,enqueue_seq=CASE WHEN attempt<attempt_limit THEN (SELECT COALESCE(MAX(enqueue_seq),0)+1 FROM tasks) ELSE enqueue_seq END,error=CASE WHEN attempt<attempt_limit THEN error ELSE 'attempt limit exhausted after lease expiry' END,worker_id=NULL,session_id=NULL,lease_deadline_ms=NULL,updated_ms=? WHERE id=? AND state=2");
                sqlite3_bind_int64(expire.get(), 1, report_time); sqlite3_bind_int64(expire.get(), 2, request->task_id());
                if (sqlite3_step(expire.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
                Statement counter(database_, "UPDATE coordinator_counters SET value=value+1 WHERE key='lease_expirations'");
                if (sqlite3_step(counter.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
            }
            if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
            if (state == v1::ASSIGNED && deadline <= report_time) {
                const auto worker = workers_.find(session);
                if (worker != workers_.end() && worker->second.outstanding) --worker->second.outstanding;
                log_event("lease_expired", request->task_id(), static_cast<std::uint64_t>(attempt),
                          worker == workers_.end() ? std::string{} : worker->second.worker_id, session);
                log_event(attempt < attempt_limit ? "task_retry" : "task_failed",
                          request->task_id(), static_cast<std::uint64_t>(attempt),
                          worker == workers_.end() ? std::string{} : worker->second.worker_id, session);
            }
            return {grpc::StatusCode::FAILED_PRECONDITION, "stale, expired, or mismatched completion"};
        }
        const bool retry = !request->succeeded() && attempt < attempt_limit;
        const int new_state = request->succeeded() ? v1::SUCCEEDED : (retry ? v1::QUEUED : v1::FAILED);
        Statement update(database_, "UPDATE tasks SET state=?,worker_id=CASE WHEN ?=1 THEN NULL ELSE worker_id END,session_id=NULL,lease_deadline_ms=NULL,result=?,error=?,updated_ms=?,receipt_session=?,receipt_attempt=?,receipt_succeeded=?,receipt_result=?,receipt_error=?,enqueue_seq=CASE WHEN ?=1 THEN (SELECT COALESCE(MAX(enqueue_seq),0)+1 FROM tasks) ELSE enqueue_seq END WHERE id=? AND state=2 AND attempt=?");
        sqlite3_bind_int(update.get(), 1, new_state); sqlite3_bind_int(update.get(), 2, retry);
        bind_text(update.get(), 3, retry ? "" : request->result()); bind_text(update.get(), 4, retry ? "" : request->error());
        sqlite3_bind_int64(update.get(), 5, report_time); bind_text(update.get(), 6, request->session_id()); sqlite3_bind_int64(update.get(), 7, request->attempt());
        sqlite3_bind_int(update.get(), 8, request->succeeded()); bind_text(update.get(), 9, request->result()); bind_text(update.get(), 10, request->error());
        sqlite3_bind_int(update.get(), 11, retry); sqlite3_bind_int64(update.get(), 12, request->task_id()); sqlite3_bind_int64(update.get(), 13, request->attempt());
        if (sqlite3_step(update.get()) != SQLITE_DONE || sqlite3_changes(database_) != 1) throw std::runtime_error(sqlite3_errmsg(database_));
        Statement receipt(database_, "INSERT INTO completion_receipts(task_id,session_id,attempt,succeeded,result,error) VALUES(?,?,?,?,?,?)");
        sqlite3_bind_int64(receipt.get(), 1, request->task_id()); bind_text(receipt.get(), 2, request->session_id());
        sqlite3_bind_int64(receipt.get(), 3, request->attempt()); sqlite3_bind_int(receipt.get(), 4, request->succeeded());
        bind_text(receipt.get(), 5, request->result()); bind_text(receipt.get(), 6, request->error());
        if (sqlite3_step(receipt.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        const auto worker = workers_.find(session);
        if (worker != workers_.end() && worker->second.outstanding) --worker->second.outstanding;
        response->set_accepted(true);
        const auto worker_id = worker == workers_.end() ? std::string{} : worker->second.worker_id;
        log_event(retry ? "task_retry" : (request->succeeded() ? "task_completed" : "task_failed"),
                  request->task_id(), request->attempt(), worker_id, request->session_id());
        return grpc::Status::OK;
    } catch (...) { execute(database_, "ROLLBACK"); return database_error(database_); }
}

grpc::Status CoordinatorService::Heartbeat(grpc::ServerContext*, const v1::HeartbeatRequest* request,
                                            v1::HeartbeatResponse* response) {
    std::lock_guard lock(mutex_);
    const auto worker = workers_.find(request->session_id());
    if (worker == workers_.end()) { response->set_session_valid(false); return {grpc::StatusCode::UNAUTHENTICATED, "worker session is invalid"}; }
    if (std::chrono::steady_clock::now() - worker->second.last_heartbeat > lease_duration_ * 3) {
        response->set_session_valid(false);
        const auto expired_session = request->session_id();
        workers_.erase(worker);
        for (auto session = process_sessions_.begin(); session != process_sessions_.end();) {
            if (session->second == expired_session) session = process_sessions_.erase(session);
            else ++session;
        }
        return {grpc::StatusCode::UNAUTHENTICATED, "worker session heartbeat expired"};
    }
    if (!execute(database_, "BEGIN IMMEDIATE")) return database_error(database_);
    const auto deadline = clock_() + lease_duration_.count();
    try {
        for (const auto& active : request->active_attempts()) {
            Statement update(database_, "UPDATE tasks SET lease_deadline_ms=?,updated_ms=? WHERE id=? AND state=2 AND session_id=? AND attempt=? AND lease_deadline_ms>?");
            sqlite3_bind_int64(update.get(), 1, deadline); sqlite3_bind_int64(update.get(), 2, clock_());
            sqlite3_bind_int64(update.get(), 3, active.task_id()); bind_text(update.get(), 4, request->session_id());
            sqlite3_bind_int64(update.get(), 5, active.attempt()); sqlite3_bind_int64(update.get(), 6, clock_());
            if (sqlite3_step(update.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        }
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        worker->second.last_heartbeat = std::chrono::steady_clock::now();
        response->set_session_valid(true);
        return grpc::Status::OK;
    } catch (const std::exception& error) {
        execute(database_, "ROLLBACK");
        return {grpc::StatusCode::INTERNAL, error.what()};
    } catch (...) {
        execute(database_, "ROLLBACK");
        return {grpc::StatusCode::INTERNAL, "unknown heartbeat transaction failure"};
    }
}

grpc::Status CoordinatorService::ExpireLeases() {
    std::lock_guard lock(mutex_);
    if (!execute(database_, "BEGIN IMMEDIATE")) return database_error(database_);
    try {
        const auto expiration_cutoff = clock_();
        Statement expired(database_, "SELECT id,session_id,attempt,attempt_limit FROM tasks WHERE state=2 AND lease_deadline_ms<=?");
        sqlite3_bind_int64(expired.get(), 1, expiration_cutoff);
        std::vector<std::pair<std::string, std::uint32_t>> counts;
        std::vector<std::tuple<std::uint64_t, std::string, std::uint64_t, bool>> expired_attempts;
        int step{};
        while ((step = sqlite3_step(expired.get())) == SQLITE_ROW) {
            const auto task_id = static_cast<std::uint64_t>(sqlite3_column_int64(expired.get(), 0));
            const auto session = column_text(expired.get(), 1);
            const auto attempt = static_cast<std::uint64_t>(sqlite3_column_int64(expired.get(), 2));
            const auto attempt_limit = static_cast<std::uint64_t>(sqlite3_column_int64(expired.get(), 3));
            expired_attempts.emplace_back(task_id, session, attempt, attempt < attempt_limit);
            const auto count = std::find_if(counts.begin(), counts.end(), [&](const auto& item) { return item.first == session; });
            if (count == counts.end()) counts.emplace_back(session, 1);
            else ++count->second;
        }
        if (step != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        Statement update(database_, "UPDATE tasks SET state=CASE WHEN attempt<attempt_limit THEN 1 ELSE 4 END,enqueue_seq=CASE WHEN attempt<attempt_limit THEN (SELECT COALESCE(MAX(enqueue_seq),0)+1 FROM tasks) ELSE enqueue_seq END,error=CASE WHEN attempt<attempt_limit THEN error ELSE 'attempt limit exhausted after lease expiry' END,worker_id=NULL,session_id=NULL,lease_deadline_ms=NULL,updated_ms=? WHERE state=2 AND lease_deadline_ms<=?");
        sqlite3_bind_int64(update.get(), 1, expiration_cutoff); sqlite3_bind_int64(update.get(), 2, expiration_cutoff);
        if (sqlite3_step(update.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        const auto expired_count = sqlite3_changes(database_);
        if (expired_count != static_cast<int>(expired_attempts.size()))
            throw std::runtime_error("lease expiration selection and update counts diverged");
        if (expired_count != 0) {
            Statement counter(database_, "UPDATE coordinator_counters SET value=value+? WHERE key='lease_expirations'");
            sqlite3_bind_int64(counter.get(), 1, expired_count);
            if (sqlite3_step(counter.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(database_));
        }
        if (!execute(database_, "COMMIT")) throw std::runtime_error(sqlite3_errmsg(database_));
        for (const auto& [session, count] : counts) {
            const auto worker = workers_.find(session);
            if (worker != workers_.end()) worker->second.outstanding = count > worker->second.outstanding ? 0 : worker->second.outstanding - count;
        }
        for (const auto& [task_id, session, attempt, retryable] : expired_attempts) {
            const auto worker = workers_.find(session);
            log_event("lease_expired", task_id, attempt,
                      worker == workers_.end() ? std::string{} : worker->second.worker_id, session);
            log_event(retryable ? "task_retry" : "task_failed", task_id, attempt,
                      worker == workers_.end() ? std::string{} : worker->second.worker_id, session);
        }
        const auto session_cutoff = std::chrono::steady_clock::now() - lease_duration_ * 3;
        for (auto worker = workers_.begin(); worker != workers_.end();) {
            if (worker->second.last_heartbeat >= session_cutoff) { ++worker; continue; }
            const auto expired_session = worker->first;
            worker = workers_.erase(worker);
            for (auto process = process_sessions_.begin(); process != process_sessions_.end();) {
                if (process->second == expired_session) process = process_sessions_.erase(process);
                else ++process;
            }
        }
        return grpc::Status::OK;
    } catch (const std::exception& error) {
        execute(database_, "ROLLBACK");
        return {grpc::StatusCode::INTERNAL, error.what()};
    } catch (...) {
        execute(database_, "ROLLBACK");
        return {grpc::StatusCode::INTERNAL, "unknown lease-expiration transaction failure"};
    }
}

grpc::Status CoordinatorService::GetMetrics(grpc::ServerContext*, const v1::GetMetricsRequest*,
                                            v1::GetMetricsResponse* response) {
    std::lock_guard lock(mutex_);
    try {
        Statement statement(database_,
            "SELECT COUNT(*),"
            "COALESCE(SUM(state=1),0),COALESCE(SUM(state=2),0),"
            "COALESCE(SUM(state=3),0),COALESCE(SUM(state=4),0),"
            "COALESCE(SUM(attempt),0),"
            "COALESCE(SUM(CASE WHEN attempt>1 THEN attempt-1 ELSE 0 END),0),"
            "(SELECT COUNT(*) FROM completion_receipts),"
            "(SELECT value FROM coordinator_counters WHERE key='lease_expirations'),"
            "(SELECT value FROM coordinator_counters WHERE key='restart_recoveries') "
            "FROM tasks");
        if (sqlite3_step(statement.get()) != SQLITE_ROW) return database_error(database_);
        response->set_total_tasks(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0)));
        response->set_queued_tasks(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 1)));
        response->set_assigned_tasks(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 2)));
        response->set_succeeded_tasks(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 3)));
        response->set_failed_tasks(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 4)));
        response->set_assignment_attempts(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 5)));
        response->set_retries(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 6)));
        response->set_accepted_completions(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 7)));
        response->set_lease_expirations(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 8)));
        response->set_restart_recoveries(static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 9)));
        response->set_registered_workers(static_cast<std::uint64_t>(workers_.size()));
        std::uint64_t capacity_slots{};
        std::uint64_t outstanding_assignments{};
        for (const auto& [session, worker] : workers_) {
            (void)session;
            capacity_slots += worker.capacity;
            outstanding_assignments += worker.outstanding;
        }
        response->set_worker_capacity_slots(capacity_slots);
        response->set_worker_outstanding_assignments(outstanding_assignments);
        return grpc::Status::OK;
    } catch (...) {
        return database_error(database_);
    }
}

}  // namespace execfabric

