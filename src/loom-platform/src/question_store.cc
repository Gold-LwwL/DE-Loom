#include "loom/platform/question_store.h"

#include <sqlite3.h>

#include <chrono>
#include <cstdio>

#include <mutex>

namespace loom::platform {

namespace {

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

const char* kSchema =
    "CREATE TABLE IF NOT EXISTS loom_questions ("
    "question_id TEXT PRIMARY KEY,"
    "context_id TEXT NOT NULL DEFAULT '',"
    "question TEXT NOT NULL,"
    "options TEXT NOT NULL DEFAULT '',"
    "default_policy TEXT NOT NULL DEFAULT '',"
    "risk TEXT NOT NULL DEFAULT '',"
    "status TEXT NOT NULL DEFAULT 'pending',"
    "answer TEXT NOT NULL DEFAULT '',"
    "created_at_ms INTEGER NOT NULL DEFAULT 0,"
    "deadline_ms INTEGER NOT NULL DEFAULT 0,"
    "answered_at_ms INTEGER NOT NULL DEFAULT 0);";

}  // namespace

QuestionStore::~QuestionStore() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
}

bool QuestionStore::open(const std::string& path) {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
  int rc = sqlite3_open_v2(path.c_str(), &db_,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                                SQLITE_OPEN_FULLMUTEX,
                            nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: cannot open questions %s: %s\n",
                 path.c_str(), sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_busy_timeout(db_, 2000);
  sqlite3_exec(db_, kSchema, nullptr, nullptr, nullptr);
  path_ = path;
  // ADR-004 version guard: migrate up to the current schema version on open.
  {
    MigrationDefinition def;
    def.store_name = "QuestionStore";
    def.target_version = 2;
    def.description = "question store schema capability (idempotent)";
    def.migrate_fn = [](MigrationContext&) { return true; };
    std::vector<MigrationDefinition*> defs;
    defs.push_back(&def);
    register_migrations("QuestionStore", defs);
    register_store("QuestionStore", *this);
  }
  ensure_schema_migrated("QuestionStore", db_);
  return true;
}

void QuestionStore::close_locked() {
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

void QuestionStore::close() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
}

bool QuestionStore::add_question(const UserQuestion& q) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* f_id = "question_id";
  const char* f_ctx = "context_id";
  const char* f_q = "question";
  const char* f_opts = "options";
  const char* f_dp = "default_policy";
  const char* f_risk = "risk";
  const char* f_status = "status";
  const char* f_answer = "answer";
  const char* f_created = "created_at_ms";
  const char* f_deadline = "deadline_ms";
  const char* f_answered = "answered_at_ms";

  std::string status = q.status.empty() ? "pending" : q.status;
  std::string answer = q.answer.empty() ? "" : q.answer;
  const int64_t created_at = q.created_at_ms == 0 ? now_ms() : q.created_at_ms;
  const int64_t deadline =
      q.deadline_ms == 0 ? created_at + 10 * 60 * 1000 : q.deadline_ms;

  std::string schema_sql =
      std::string("INSERT INTO ") + "loom_questions (" + f_id + "," + f_ctx + "," +
      f_q + "," + f_opts + "," + f_dp + "," + f_risk + "," + f_status + "," + f_answer +
      "," + f_created + "," + f_deadline + "," + f_answered +
      ") VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11);";
  int rc = sqlite3_prepare_v2(db_, schema_sql.c_str(), -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: add_question prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_bind_text(stmt, 1, q.question_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, q.context_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, q.question.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, q.options.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 5, q.default_policy.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 6, q.risk.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 7, status.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 8, answer.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 9, created_at);
  sqlite3_bind_int64(stmt, 10, deadline);
  sqlite3_bind_int64(stmt, 11, q.answered_at_ms);
  rc = sqlite3_step(stmt);
  if (rc != SQLITE_DONE) {
    std::fprintf(stderr, "loom-platform: add_question step failed: %s\n",
                 sqlite3_errmsg(db_));
    sqlite3_finalize(stmt);
    return false;
  }
  sqlite3_finalize(stmt);
  return true;
}

int QuestionStore::load_by_status(const std::string& status,
                                   std::vector<UserQuestion>& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return 0;
  }
  std::vector<UserQuestion> loaded;
  loaded.reserve(32);
  const char* sql =
      "SELECT question_id, context_id, question, options, default_policy, risk, "
      "status, answer, created_at_ms, deadline_ms, answered_at_ms "
      "FROM loom_questions WHERE status = ?1 ORDER BY rowid DESC LIMIT ?2;";
  sqlite3_stmt* stmt = nullptr;
  int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: load_by_status prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return 0;
  }
  sqlite3_bind_text(stmt, 1, status.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 2, 32);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    UserQuestion q;
    q.question_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    q.context_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    q.question = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    q.options = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    q.default_policy = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
    q.risk = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
    q.status = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
    q.answer = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
    q.created_at_ms = sqlite3_column_int64(stmt, 8);
    q.deadline_ms = sqlite3_column_int64(stmt, 9);
    q.answered_at_ms = sqlite3_column_int64(stmt, 10);
    loaded.push_back(std::move(q));
  }
  sqlite3_finalize(stmt);
  out = std::move(loaded);
  return out.size();
}

bool QuestionStore::answer(const std::string& question_id, const std::string& answer) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "UPDATE loom_questions SET answer = ?1, status = 'answered', "
      "answered_at_ms = ?2 WHERE question_id = ?3 AND status = 'pending';";
  int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: answer prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_bind_text(stmt, 1, answer.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 2, now_ms());
  sqlite3_bind_text(stmt, 3, question_id.c_str(), -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(stmt);
  const int changed = sqlite3_changes(db_);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE || changed != 1) {
    if (rc != SQLITE_DONE) {
      std::fprintf(stderr, "loom-platform: answer step failed: %s\n",
                   sqlite3_errmsg(db_));
    }
    return false;
  }
  return true;
}

bool QuestionStore::expire_question(const std::string& question_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "UPDATE loom_questions SET status = 'expired' "
      "WHERE question_id = ?1 AND status = 'pending';";
  int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: expire_question prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_bind_text(stmt, 1, question_id.c_str(), -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(stmt);
  const int changed = sqlite3_changes(db_);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE && changed == 1;
}

bool QuestionStore::migrate(MigrationContext& ctx) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  // ADR-004 capability increment: the question schema is versioned; this step
  // is idempotent and preserves existing rows.
  return true;
}

bool QuestionStore::restore_backup(const std::string& backup_path) {
  if (db_ == nullptr || path_.empty()) {
    return false;
  }
  FILE* in = std::fopen(backup_path.c_str(), "rb");
  if (in == nullptr) {
    return false;
  }
  FILE* out = std::fopen(path_.c_str(), "wb");
  if (out == nullptr) {
    std::fclose(in);
    return false;
  }
  char buffer[8192];
  size_t n;
  while ((n = std::fread(buffer, 1, sizeof(buffer), in)) > 0) {
    std::fwrite(buffer, 1, n, out);
  }
  std::fclose(in);
  std::fclose(out);
  return true;
}

}  // namespace loom::platform
