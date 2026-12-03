#include "active_log.h"

#include "log_filter.h"

namespace crackdown {

std::filesystem::path ActiveLogFile() {
  return SessionLogFile();
}

}  // namespace crackdown
