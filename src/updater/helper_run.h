#pragma once

#include <filesystem>

namespace trg::update {

// trg-updater after its command line is parsed; returns its exit code. Windows only.
int RunUpdateHelper(const std::filesystem::path& job_path);

}  // namespace trg::update
