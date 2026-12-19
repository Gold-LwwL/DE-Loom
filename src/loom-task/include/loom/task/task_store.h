#pragma once

#include <functional>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "loom/task/task.h"
#include "loom/platform/event.h"
#include "loom/platform/schema_migration.h"

struct sqlite3;

namespace loom::task {

// Legacy event sink: (event_type, payload).
using EventSink = std::function<void(const std::string&, const std::string&)>;
// Full envelope sink used by the desktop runtime. When set, it takes
// precedence over the legacy sink so correlation/causation are preserved.
using EnvelopeSink = std::function<void(const loom::platform::EventEnvelope&)>;

// Minimal SQLite-backed Task Engine (docs/09): persistent tasks with legal
// state-machine transitions, history, and event emission for task lifecycle.
// Brain only creates proposals (Draft/Blocked); execution is not part of this store.
class TaskStore : public loom::platform::SchemaStore {
 public:
  TaskStore() = default;
  ~TaskStore();

  TaskStore(const TaskStore&) = delete;
  TaskStore& operator=(const TaskStore&) = delete;

  bool open(const std::string& path);
  void close();

  void set_event_sink(EventSink sink) { sink_ = std::move(sink); }
  void set_envelope_sink(EnvelopeSink sink) { envelope_sink_ = std::move(sink); }

  // Creates a task in Draft state; emits task.created event.
  // Returns the assigned task id, or an empty string on failure.
  std::string create_task(const Task& task, const std::string& actor,
                          const std::string& event_id = "",
                          const std::string& correlation_id = "",
                          const std::string& causation_id = "");

  // Moves a task to a new state if the transition is legal; records history.
  bool transition_task(const std::string& task_id, TaskState from, TaskState to,
                       const std::string& reason, const std::string& actor,
                       const std::string& event_id = "",
                       const std::string& correlation_id = "",
                       const std::string& causation_id = "");

  bool load_task(const std::string& task_id, Task& out);

  // Persists the worker identity and final execution result. State must already
  // have been moved by the legal TaskStore state machine.
  bool record_execution(const std::string& task_id,
                        const std::string& worker_name,
                        const std::string& result, const std::string& error,
                        TaskState state, const std::string& actor,
                        const std::string& event_id = "",
                        const std::string& correlation_id = "",
                        const std::string& causation_id = "");

  // Appends a durable execution checkpoint for crash recovery.
  bool append_checkpoint(const TaskCheckpoint& checkpoint);

  std::vector<TaskCheckpoint> load_checkpoints(const std::string& task_id) const;

  // Loads all tasks; used by recovery/reconciliation.
  std::vector<Task> load_all();

  // Persistence of the next free task id (lexicographic sequence).
  std::string next_task_id();

  // ADR-004: schema migration hooks (capability increment only).
  const char* store_name() const { return "TaskStore"; }
  int64_t schema_version() const { return 2; }
  bool migrate(loom::platform::MigrationContext& ctx);
  bool restore_backup(const std::string& backup_path);
  const std::string& db_path() const { return path_; }

 private:
  void emit_event(const std::string& event_type, const std::string& payload,
                  const std::string& event_id = "",
                  const std::string& correlation_id = "",
                  const std::string& causation_id = "");
  // Closes the database handle; caller must hold mutex_.
  void close_locked();
  // Computes the next task id; caller must hold mutex_.
  std::string next_task_id_locked();

  std::string path_;

  sqlite3* db_ = nullptr;
  EventSink sink_;
  EnvelopeSink envelope_sink_;
  std::atomic<uint64_t> event_sequence_{0};
  mutable std::mutex mutex_;
};

}  // namespace loom::task
