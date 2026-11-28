#include "loom/platform/model_gateway.h"

#include <cstdio>

#include <curl/curl.h>

#include <mutex>

namespace loom::platform {

namespace {

std::string g_temp_buf;

size_t write_callback(char* ptr, size_t size, size_t nmemb, void* userdata) {
  auto* buf = static_cast<std::string*>(userdata);
  buf->append(ptr, size * nmemb);
  return size * nmemb;
}

}  // namespace

ModelGateway::~ModelGateway() { global_cleanup(); }

void ModelGateway::global_cleanup() {
  if (curl_ != nullptr) {
    curl_easy_cleanup(curl_);
    curl_ = nullptr;
  }
}

void ModelGateway::configure(const std::string& base_url) {
  std::lock_guard<std::mutex> lock(mutex_);
  base_url_ = base_url;
  global_cleanup();
  curl_ = curl_easy_init();
  if (curl_ == nullptr) {
    std::fprintf(stderr, "loom-platform: curl_easy_init failed\n");
    return;
  }
  CURL* easy = curl_;
  curl_easy_setopt(easy, CURLOPT_URL, base_url.c_str());
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &g_temp_buf);
  curl_easy_setopt(easy, CURLOPT_TIMEOUT, 5);
  curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
  enabled_ = true;
}

std::string ModelGateway::post_json(const std::string& path,
                                     const std::string& json_body) {
  if (!enabled_) {
    return {};
  }
  if (curl_ == nullptr) {
    curl_easy_init();
    if (curl_ == nullptr) {
      return {};
    }
  }
  CURL* easy = curl_;
  std::lock_guard<std::mutex> lock(mutex_);
  char url[4096];
  std::snprintf(url, sizeof(url), "%s%s", base_url_.c_str(), path.c_str());
  curl_easy_setopt(easy, CURLOPT_URL, url);
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &g_temp_buf);
  curl_easy_setopt(easy, CURLOPT_POST, 1L);
  curl_easy_setopt(easy, CURLOPT_POSTFIELDS, json_body.c_str());
  curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                   static_cast<long>(json_body.size()));
  CURLcode rc = curl_easy_perform(easy);
  if (rc != CURLE_OK) {
    std::fprintf(stderr, "loom-platform: model gateway POST %s failed: %s\n",
                 path.c_str(), curl_easy_strerror(rc));
    return {};
  }
  std::string body = g_temp_buf;
  g_temp_buf.clear();
  return body;
}

std::string ModelGateway::get(const std::string& path) {
  if (!enabled_) {
    return {};
  }
  if (curl_ == nullptr) {
    curl_easy_init();
    if (curl_ == nullptr) {
      return {};
    }
  }
  CURL* easy = curl_;
  std::lock_guard<std::mutex> lock(mutex_);
  char url[4096];
  std::snprintf(url, sizeof(url), "%s%s", base_url_.c_str(), path.c_str());
  curl_easy_setopt(easy, CURLOPT_URL, url);
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &g_temp_buf);
  curl_easy_setopt(easy, CURLOPT_TIMEOUT, 5);
  CURLcode rc = curl_easy_perform(easy);
  if (rc != CURLE_OK) {
    std::fprintf(stderr, "loom-platform: model gateway GET %s failed: %s\n",
                 path.c_str(), curl_easy_strerror(rc));
    return {};
  }
  std::string body = g_temp_buf;
  g_temp_buf.clear();
  return body;
}

}  // namespace loom::platform
