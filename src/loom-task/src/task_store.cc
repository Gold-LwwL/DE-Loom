#include "loom/task/task_store.h"

#include <sqlite3.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <sstream>

namespace loom::task {

namespace {

constexpr const char* kSchema =
    "CREATE TABLE IF NOT EXISTS loom_tasks ("
    "task_id TEXT PRIMARY KEY,"
    "identity TEXT NOT NULL DEFAULT '',"
    "description TEXT NOT NULL DEFAULT '',"
    "inputs TEXT NOT NULL DEFAULT '',"
    "parameters TEXT NOT NULL DEFAULT '',"
    "dependencies TEXT NOT NULL DEFAULT '',"
    "priority TEXT NOT NULL DEFAULT '',"
    "state TEXT NOT NULL DEFAULT 'draft',"
    "progress INTEGER NOT NULL DEFAULT 0,"
    "execution TEXT NOT NULL DEFAULT '',"
    "result TEXT NOT NULL DEFAULT '',"
    "recovery_policy TEXT NOT NULL DEFAULT '',"
    "created_at_ms INTEGER NOT NULL DEFAULT 0,"
    "updated_at_ms INTEGER NOT NULL DEFAULT 0,"
    "history TEXT NOT NULL DEFAULT '')";

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string encode_history(const Task& task) {
  std::string out;
  for (const auto& line : task.history) {
    if (!out.empty()) {
      out += ";";
    }
    out += line;
  }
  return out;
}

void decode_history(const char* text, std::vector<std::string>& out) {
  out.clear();
  if (text == nullptr) {
    return;
  }
  std::string all = text;
  std::istringstream iss(all);
  std::string item;
  while (std::getline(iss, item, ';')) {
    if (!item.empty()) {
      out.push_back(item);
    }
  }
}

}  // namespace

TaskStore::~TaskStore() { close(); }

bool TaskStore::open(const std::string& path) {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
  int rc = sqlite3_open_v2(path.c_str(), &db_,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                                SQLITE_OPEN_FULLMUTEX,
                            nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-task: cannot open %s: %s\n", path.c_str(),
                 sqlite3_errmsg(db_));
    close_locked();
    return false;
  }
  sqlite3_busy_timeout(db_, 2000);
  sqlite3_exec(db_, kSchema, nullptr, nullptr, nullptr);
  return true;
}

void TaskStore::close_locked() {
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

void TaskStore::close() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
}

void TaskStore::emit_event(const std::string& event_type,
                           const std::string& payload) {
  if (sink_) {
    sink_(event_type, payload);
  }
}

std::string TaskStore::next_task_id_locked() {
  if (db_ == nullptr) {
    return "task-1";
  }
  // Scan for the largest "task-<number>" suffix so legacy/free-form ids never
  // shadow the sequence.
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT task_id FROM loom_tasks;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return "task-1";
  }
  long next = 1;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    const unsigned char* text = sqlite3_column_text(stmt, 0);
    if (text == nullptr) {
      continue;
    }
    const std::string id = reinterpret_cast<const char*>(text);
    const std::string prefix = "task-";
    if (id.rfind(prefix, 0) != 0) {
      continue;
    }
    const long n = std::strtol(id.c_str() + prefix.size(), nullptr, 10);
    if (n >= next) {
      next = n + 1;
    }
  }
  sqlite3_finalize(stmt);
  return "task-" + std::to_string(next);
}

std::string TaskStore::next_task_id() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return "task-1";
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT task_id FROM loom_tasks;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return "task-1";
  }
  long next = 1;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    const unsigned char* text = sqlite3_column_text(stmt, 0);
    if (text == nullptr) continue;
    const std::string id = reinterpret_cast<const char*>(text);
    const std::string prefix = "task-";
    if (id.rfind(prefix, 0) != 0) continue;
    const long n = std::strtol(id.c_str() + prefix.size(), nullptr, 10);
    if (n >= next) next = n + 1;
  }
  sqlite3_finalize(stmt);
  return "task-" + std::to_string(next);
}

std::string TaskStore::create_task(const Task& task, const std::string& actor) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return std::string();
  }
  const std::string id = next_task_id_locked();
  std::string history = encode_history(task);
  if (history.empty()) {
    history = std::to_string(now_ms()) + "|created|" + actor;
  } else {
    history += ";";
    history += std::to_string(now_ms()) + "|created|" + actor;
  }

  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT INTO loom_tasks (task_id, identity, description, inputs, parameters,"
      " dependencies, priority, state, progress, execution, result, recovery_policy,"
      " created_at_ms, updated_at_ms, history)"
      " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15);";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-task: create_task prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return std::string();
  }
  const int64_t now = now_ms();
  sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, task.identity.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, task.description.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, task.inputs.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 5, task.parameters.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 6, task.dependencies.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 7, task.priority.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 8, to_string(task.state), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 9, task.progress);
  sqlite3_bind_text(stmt, 10, task.execution.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 11, task.result.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 12, task.recovery_policy.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 13, now);
  sqlite3_bind_int64(stmt, 14, now);
  sqlite3_bind_text(stmt, 15, history.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    std::fprintf(stderr, "loom-task: create_task step failed: %s\n",
                 sqlite3_errmsg(db_));
    return std::string();
  }
  emit_event("task.created", "task_id=" + id + " identity=" + task.identity +
                                  " state=" + to_string(task.state));
  return id;
}

bool TaskStore::transition_task(const std::string& task_id, TaskState from,
                                 TaskState to, const std::string& reason,
                                 const std::string& actor) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  if (!is_valid_transition(from, to)) {
    return false;
  }

  // Read existing history to append.
  std::string history;
  {
    sqlite3_stmt* read = nullptr;
    const char* read_sql = "SELECT history FROM loom_tasks WHERE task_id = ?1;";
    if (sqlite3_prepare_v2(db_, read_sql, -1, &read, nullptr) == SQLITE_OK) {
      sqlite3_bind_text(read, 1, task_id.c_str(), -1, SQLITE_TRANSIENT);
      if (sqlite3_step(read) == SQLITE_ROW &&
          sqlite3_column_text(read, 0) != nullptr) {
        history = reinterpret_cast<const char*>(sqlite3_column_text(read, 0));
      }
      sqlite3_finalize(read);
    }
  }
  const std::string entry =
      std::to_string(now_ms()) + "|" + to_string(from) + "->" + to_string(to) +
      "|" + actor + "|" + reason;
  if (!history.empty()) {
    history += ";";
  }
  history += entry;

  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "UPDATE loom_tasks SET state = ?1, updated_at_ms = ?2, history = ?3"
      " WHERE task_id = ?4;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-task: transition prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_bind_text(stmt, 1, to_string(to), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 2, now_ms());
  sqlite3_bind_text(stmt, 3, history.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, task_id.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    std::fprintf(stderr, "loom-task: transition step failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  emit_event("task.transition", "task_id=" + task_id + " from=" +
                                    to_string(from) + " to=" + to_string(to) +
                                    " reason=" + reason);
  return true;
}

bool TaskStore::load_task(const std::string& task_id, Task& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT task_id, identity, description, inputs, parameters, dependencies,"
      " priority, state, progress, execution, result, recovery_policy,"
      " created_at_ms, updated_at_ms, history"
      " FROM loom_tasks WHERE task_id = ?1;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, task_id.c_str(), -1, SQLITE_TRANSIENT);
  bool found = false;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    Task task;
    task.task_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    task.identity = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    task.description = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    task.inputs = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    task.parameters = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
    task.dependencies = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
    task.priority = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
    TaskState state = TaskState::Draft;
    from_string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7)), state);
    task.state = state;
    task.progress = sqlite3_column_int(stmt, 8);
    task.execution = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
    task.result = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 10));
    task.recovery_policy = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11));
    task.created_at_ms = sqlite3_column_int64(stmt, 12);
    task.updated_at_ms = sqlite3_column_int64(stmt, 13);
    decode_history(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 14)),
                   task.history);
    out = std::move(task);
    found = true;
  }
  sqlite3_finalize(stmt);
  return found;
}

std::vector<Task> TaskStore::load_all() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<Task> tasks;
  if (db_ == nullptr) {
    return tasks;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT task_id, identity, description, inputs, parameters, dependencies,"
      " priority, state, progress, execution, result, recovery_policy,"
      " created_at_ms, updated_at_ms, history FROM loom_tasks ORDER BY task_id;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return tasks;
  }
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    Task task;
    task.task_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    task.identity = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    task.description = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    task.inputs = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    task.parameters = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
    task.dependencies = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
    task.priority = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
    TaskState state = TaskState::Draft;
    from_string(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7)), state);
    task.state = state;
    task.progress = sqlite3_column_int(stmt, 8);
    task.execution = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
    task.result = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 10));
    task.recovery_policy = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11));
    task.created_at_ms = sqlite3_column_int64(stmt, 12);
    task.updated_at_ms = sqlite3_column_int64(stmt, 13);
    decode_history(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 14)),
                   task.history);
    tasks.push_back(std::move(task));
  }
  sqlite3_finalize(stmt);
  return tasks;
}

}  // namespace loom::task