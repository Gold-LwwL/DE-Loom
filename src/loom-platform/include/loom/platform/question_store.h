#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/schema_migration.h"

struct sqlite3;

namespace loom::platform {

// Persistent user question per docs/03: question_id, context_id, task_id,
// question, options, default_policy, risk, created_at, deadline, status,
// answer, answered_at.
struct UserQuestion {
  std::string question_id;
  std::string context_id;
  std::string question;
  std::string options;
  std::string default_policy;
  std::string risk;
  int64_t created_at_ms = 0;
  int64_t deadline_ms = 0;
  std::string status;  // pending|answered|cancelled|expired
  std::string answer;
  int64_t answered_at_ms = 0;
};

class QuestionStore : public SchemaStore {
 public:
  QuestionStore() = default;
  ~QuestionStore();

  QuestionStore(const QuestionStore&) = delete;
  QuestionStore& operator=(const QuestionStore&) = delete;

  bool open(const std::string& path);
  void close();

  // Inserts a pending question; returns false on error.
  bool add_question(const UserQuestion& question);

  // Loads questions with the given status (e.g. "pending"); returns count.
  int load_by_status(const std::string& status, std::vector<UserQuestion>& out);

  // Records an answer and sets status to answered; returns false on error.
  bool answer(const std::string& question_id, const std::string& answer);

  // Marks a pending question as expired (used by Patrol); returns false on error.
  bool expire_question(const std::string& question_id);

  // ADR-004: schema migration hooks (capability increment only).
  const char* store_name() const { return "QuestionStore"; }
  int64_t schema_version() const { return 2; }
  bool migrate(MigrationContext& ctx);
  bool restore_backup(const std::string& backup_path);
  const std::string& db_path() const { return path_; }

 private:
  std::string path_;

  // Closes the database handle; caller must hold mutex_.
  void close_locked();

  sqlite3* db_ = nullptr;
  mutable std::mutex mutex_;
};

}  // namespace loom::platform
