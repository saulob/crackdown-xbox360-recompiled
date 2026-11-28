#pragma once

#include <cstddef>
#include <cstdint>

namespace crackdown {

struct EmbeddedFile {
  const char* name;
  const uint8_t* data;
  size_t size;
};

}  // namespace crackdown
