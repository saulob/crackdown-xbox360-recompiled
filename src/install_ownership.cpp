#include "install_ownership.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <vector>

#include "content_fs.h"

namespace crackdown {
namespace {

namespace fs = std::filesystem;

std::string ToLower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

bool IsMarkerName(const std::string& name) {
  return name.size() > 2 && name.front() == '.' && name.ends_with("-install");
}

// A recognized Crackdown executable: the base game's default.xex at the install root.
bool HasCrackdownExecutable(const fs::path& dir) {
  std::error_code ec;
  const fs::path direct = dir / "default.xex";
  if (fs::is_regular_file(direct, ec) && !ec) {
    return true;
  }
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (ec || !entry.is_regular_file(ec)) {
      continue;
    }
    if (ToLower(entry.path().filename().string()) == "default.xex") {
      return true;
    }
  }
  return false;
}

}  // namespace

OwnershipResult ValidateDestinationOwnership(const fs::path& destination, uint32_t expected_title_id) {
  OwnershipResult result;
  std::error_code ec;
  if (destination.empty()) {
    result.status = OwnershipStatus::kAmbiguous;
    result.detail = "no destination folder was given";
    return result;
  }
  if (content_fs::IsLink(destination)) {
    result.status = OwnershipStatus::kUnsafe;
    result.detail = "the destination is a link";
    return result;
  }
  if (!fs::exists(destination, ec)) {
    result.status = OwnershipStatus::kEmpty;
    result.detail = "the destination does not exist yet";
    return result;
  }
  if (!fs::is_directory(destination, ec)) {
    result.status = OwnershipStatus::kForeign;
    result.detail = "the destination is not a folder";
    return result;
  }

  bool empty = true;
  std::vector<std::string> foreign_markers;
  bool our_marker = false;
  for (const auto& entry : fs::directory_iterator(destination, ec)) {
    if (ec) {
      break;
    }
    empty = false;
    const std::string name = entry.path().filename().string();
    if (name == kOwnershipMarkerFile) {
      our_marker = true;
      continue;
    }
    if (IsMarkerName(name)) {
      foreign_markers.push_back(name);
    }
  }

  if (empty) {
    result.status = OwnershipStatus::kEmpty;
    result.detail = "the destination is empty";
    return result;
  }
  if (!foreign_markers.empty()) {
    result.status = OwnershipStatus::kForeign;
    result.detail = "the destination carries another title's install marker (" + foreign_markers.front() + ")";
    return result;
  }
  if (our_marker || HasCrackdownExecutable(destination)) {
    result.status = OwnershipStatus::kOwned;
    result.detail = our_marker ? "the destination is a verified Crackdown install"
                               : "the destination holds a Crackdown executable (legacy install)";
    return result;
  }
  result.status = OwnershipStatus::kAmbiguous;
  result.detail = "the destination is non-empty and is not a recognized Crackdown install";
  (void)expected_title_id;
  return result;
}

bool WriteOwnershipMarker(const fs::path& destination, uint32_t title_id) {
  std::error_code ec;
  if (!fs::is_directory(destination, ec)) {
    return false;
  }
  const fs::path marker = destination / kOwnershipMarkerFile;
  std::ofstream out(marker, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  static constexpr char kDigits[] = "0123456789ABCDEF";
  std::string hex(8, '0');
  for (int i = 0; i < 8; ++i) {
    hex[size_t(7 - i)] = kDigits[title_id & 0xF];
    title_id >>= 4;
  }
  out << "crackdown-install 1\nTitle ID: " << hex << "\n";
  return bool(out);
}

}  // namespace crackdown
