#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "setting_names.h"

namespace crackdown {

// Reads a value under the current name, then the v0.10 name; always writes the current name.
template <typename Store>
class StoredSettingsView {
 public:
  explicit StoredSettingsView(Store& store) : store_(store) {}

  std::string Get(std::string_view key, std::string_view fallback) const {
    const std::string stored = store_.Get(StoredSettingName(key), "");
    return stored.empty() ? store_.Get(key, fallback) : stored;
  }

  void Set(std::string_view key, std::string value) { store_.Set(StoredSettingName(key), std::move(value)); }

 private:
  Store& store_;
};

}  // namespace crackdown
