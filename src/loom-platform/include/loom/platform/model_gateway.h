#pragma once

#include <mutex>
#include <string>

#include <curl/curl.h>

namespace loom::platform {

// Minimal model gateway (docs/03 Section 9, docs/14 Section 3): accesses a
// local model HTTP API. Model responses are suggestions only; the gateway
// never executes commands. Enabled only when configured; otherwise all calls
// fail with disabled so the system keeps running without a model.
class ModelGateway {
 public:
  ModelGateway() = default;
  ~ModelGateway();

  ModelGateway(const ModelGateway&) = delete;
  ModelGateway& operator=(const ModelGateway&) = delete;

  // Enables the gateway with a base URL (e.g. http://127.0.0.1:11434).
  void configure(const std::string& base_url);
  bool enabled() const { return enabled_; }

  // Sends a POST with JSON body and returns the HTTP response body.
  std::string post_json(const std::string& path, const std::string& json_body);

  // Sends a GET request and returns the body.
  std::string get(const std::string& path);

 private:
  void global_cleanup();

  std::mutex mutex_;

  std::string base_url_;
  bool enabled_ = false;
  CURL* curl_ = nullptr;
};

}  // namespace loom::platform
