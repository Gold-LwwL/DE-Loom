#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "loom/schedule/worker.h"

namespace loom::schedule {

struct ExecutionRequest;

using ApplicationActionCallback = std::function<WorkerResult(
    const std::string& action, const std::string& application_id,
    const std::vector<std::string>& args,
    const std::vector<std::pair<std::string, std::string>>& env)>;

std::unique_ptr<Worker> make_command_worker(const ExecutionRequest& request);
std::unique_ptr<Worker> make_document_worker(const ExecutionRequest& request);
std::unique_ptr<Worker> make_application_worker(
    const ExecutionRequest& request, ApplicationActionCallback callback);

}  // namespace loom::schedule
