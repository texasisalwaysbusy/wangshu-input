#pragma once

#include "prediction_task.h"
#include <filesystem>

namespace wangshu {
// Optional development bundle with a fixed runtime and assets next to the
// compiled service. Creation is cheap. Initialization happens on the worker.
PredictionTask::Provider makeBundledNextWord(const std::filesystem::path& location);
}
