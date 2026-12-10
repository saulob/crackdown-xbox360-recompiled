#include "launcher_bug_report_client.h"

#include "service_endpoints.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>

#include "updater/json.h"
#include "log_path.h"
#include "log_retention.h"

namespace crackdown {
namespace {

namespace fs = std::filesystem;

std::string JsonEscape(std::string_view input) {
  std::string out;
  out.reserve(input.size() + 8);
  for (const char ch : input) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch)));
          out += buf;
        } else {
          out.push_back(ch);
        }
    }
  }
  return out;
}

size_t Utf8CharCount(std::string_view text) {
  size_t count = 0;
  for (const char ch : text) {
    if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

std::string ReadString(const trg::update::json::Value& object, std::string_view key) {
  const trg::update::json::Value* field = object.Find(key);
  return field && field->IsString() ? field->AsString() : std::string();
}

int64_t ReadInt(const trg::update::json::Value& object, std::string_view key) {
  const trg::update::json::Value* field = object.Find(key);
  if (!field) {
    return 0;
  }
  if (field->IsNumber()) {
    return static_cast<int64_t>(field->AsNumber());
  }
  return 0;
}

bool ReadBool(const trg::update::json::Value& object, std::string_view key) {
  const trg::update::json::Value* field = object.Find(key);
  return field && field->IsBool() ? field->AsBool() : false;
}

uint64_t ReadUInt(const trg::update::json::Value& object, std::string_view key) {
  const trg::update::json::Value* field = object.Find(key);
  if (field && field->IsNumber()) {
    return static_cast<uint64_t>(field->AsNumber());
  }
  return 0;
}

}  // namespace

std::string BuildBugReportJson(const BugReportPayload& payload) {
  std::string json;
  json.reserve(256 + payload.log_text.size());
  json += "{\"description\":\"";
  json += JsonEscape(payload.description);
  json += "\",\"launcher_version\":\"";
  json += JsonEscape(payload.launcher_version);
  json += "\",\"game_build\":\"";
  json += JsonEscape(payload.game_build);
  json += "\",\"title_id\":\"";
  json += JsonEscape(payload.title_id);
  json += "\",\"media_id\":\"";
  json += JsonEscape(payload.media_id);
  json += "\",\"runtime\":\"";
  json += JsonEscape(payload.runtime);
  json += "\",\"operating_system\":\"";
  json += JsonEscape(payload.operating_system);
  json += "\",\"log_file\":\"";
  json += JsonEscape(payload.log_file);
  json += "\",\"log_clipped\":\"";
  json += payload.log_clipped ? "yes" : "no";
  json += "\",\"log_text\":\"";
  json += JsonEscape(payload.log_text);
  json += "\"";
  if (payload.has_dump) {
    json += ",\"dump_file\":\"";
    json += JsonEscape(payload.dump_file);
    json += "\",\"dump_bytes\":";
    json += std::to_string(payload.dump_bytes);
  }
  if (!payload.client_key.empty()) {
    json += ",\"client_key\":\"";
    json += JsonEscape(payload.client_key);
    json += "\"";
  }
  if (!payload.receipt.empty()) {
    json += ",\"receipt\":\"";
    json += JsonEscape(payload.receipt);
    json += "\"";
  }
  json += "}";
  return json;
}

std::string BugReportPreviewText(const BugReportPayload& payload) {
  std::string out;
  out += "Description:\n";
  out += payload.description;
  out += "\n\nGame build: ";
  out += payload.game_build;
  out += "\nTitle ID: ";
  out += payload.title_id.empty() ? "(unknown)" : payload.title_id;
  out += "\nMedia ID: ";
  out += payload.media_id.empty() ? "(unknown)" : payload.media_id;
  out += "\nRuntime: ";
  out += payload.runtime.empty() ? "(unknown)" : payload.runtime;
  out += "\nLauncher version: ";
  out += payload.launcher_version;
  out += "\nOperating system: ";
  out += payload.operating_system;
  out += "\nSelected log: ";
  out += payload.log_file;
  out += payload.log_clipped ? "\nLog: only the end was sent (truncated)" : "\nLog: the full selected content was sent";
  out += "\n\nLog content:\n";
  out += payload.log_text;
  if (payload.has_dump) {
    out += "\n\nCrash dump attachment: ";
    out += payload.dump_file;
    out += " (";
    out += std::to_string(payload.dump_bytes);
    out += " bytes). Crash dumps may contain portions of process memory and potentially private information; the dump is "
           "accessible only to the authorized developer.";
  }
  return out;
}

std::string GenerateBugReportReceipt() {
  static thread_local std::mt19937 rng([] {
    std::random_device rd;
    const auto now = static_cast<uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return std::mt19937(static_cast<uint32_t>(rd() ^ now));
  }());
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(kBugReportReceiptHexDigits);
  for (size_t i = 0; i < kBugReportReceiptHexDigits / 2; ++i) {
    const uint32_t byte = rng() & 0xFFu;
    out.push_back(kHex[byte >> 4]);
    out.push_back(kHex[byte & 0xF]);
  }
  return out;
}

std::string GenerateBugReportClientKey() { return GenerateBugReportReceipt(); }

std::string ResolveBugReportEndpoint(std::string_view override_url, std::string_view default_url) {
  auto trim = [](std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
  };
  override_url = trim(override_url);
  default_url = trim(default_url);
  if (IsRetiredServiceUrl(override_url)) override_url = {};
  std::string_view url = override_url.empty() ? default_url : override_url;
  while (url.ends_with('/')) url.remove_suffix(1);
  const auto scheme = url.starts_with("https://") ? 8u : url.starts_with("http://") ? 7u : 0u;
  if (!scheme || url.size() <= scheme || url[scheme] == '/' ||
      url.find_first_of("?#@ \t\r\n") != std::string_view::npos) return {};
  if (scheme == 7 && !url.substr(scheme).starts_with("localhost:") &&
      !url.substr(scheme).starts_with("127.0.0.1:")) return {};
  return std::string(url);
}

bool BugReportSendEnabled(std::string_view endpoint, bool busy) {
  return !endpoint.empty() && !busy;
}

bool ValidateBugReportDescription(std::string_view description, std::string* reason) {
  const size_t chars = Utf8CharCount(description);
  if (chars == 0) {
    if (reason) *reason = "empty";
    return false;
  }
  if (chars < kBugReportDescriptionMinChars) {
    if (reason) *reason = "too_short";
    return false;
  }
  if (chars > kBugReportDescriptionMaxChars) {
    if (reason) *reason = "too_large";
    return false;
  }
  return true;
}

BugReportHistory::BugReportHistory(fs::path file_path) : file_path_(std::move(file_path)) {}

void BugReportHistory::Load() {
  reports_.clear();
  std::error_code ec;
  if (file_path_.empty() || !fs::is_regular_file(file_path_, ec) || ec) {
    return;
  }
  const uintmax_t size = fs::file_size(file_path_, ec);
  if (ec || size == 0) {
    return;
  }
  constexpr uintmax_t kMaxHistoryBytes = 4u << 20;
  std::ifstream in(file_path_, std::ios::binary);
  if (!in) {
    return;
  }
  std::string text;
  if (size <= kMaxHistoryBytes) {
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  } else {
    return;  // implausibly large; treat as damaged without reading it all
  }
  in.close();  // release the handle so the damaged file can be renamed on Windows
  std::string parse_error;
  const std::optional<trg::update::json::Value> root = trg::update::json::Parse(text, &parse_error);
  if (!root || !root->IsObject()) {
    const fs::path damaged = fs::path(file_path_.string() + ".damaged");
    std::error_code rm_ec;
    fs::remove(damaged, rm_ec);
    std::error_code ren_ec;
    fs::rename(file_path_, damaged, ren_ec);
    return;
  }
  const trg::update::json::Value* list = root->Find("reports");
  if (!list || !list->IsArray()) {
    return;
  }
  for (const trg::update::json::Value& item : list->AsArray()) {
    if (!item.IsObject()) {
      continue;
    }
    TrackedBugReport report;
    report.ticket = ReadString(item, "ticket");
    report.receipt = ReadString(item, "receipt");
    report.client_key = ReadString(item, "client_key");
    report.submitted_at = ReadInt(item, "submitted_at");
    report.description = ReadString(item, "description");
    report.log_file = ReadString(item, "log_file");
    report.launcher_version = ReadString(item, "launcher_version");
    report.game_build = ReadString(item, "game_build");
    report.title_id = ReadString(item, "title_id");
    report.media_id = ReadString(item, "media_id");
    report.runtime = ReadString(item, "runtime");
    report.operating_system = ReadString(item, "operating_system");
    report.status = ReadString(item, "status");
    if (report.status.empty()) {
      report.status = "new";
    }
    report.status_updated_at = ReadInt(item, "status_updated_at");
    report.fixed_version = ReadString(item, "fixed_version");
    report.player_message = ReadString(item, "player_message");
    report.test_feedback = ReadString(item, "test_feedback");
    report.test_feedback_revision = ReadInt(item, "test_feedback_revision");
    report.unseen = ReadBool(item, "unseen");
    report.message_unseen = ReadBool(item, "message_unseen");
    report.unavailable = ReadBool(item, "unavailable");
    report.has_dump = ReadBool(item, "has_dump");
    report.dump_file = ReadString(item, "dump_file");
    report.dump_bytes = ReadUInt(item, "dump_bytes");
    report.dump_status = ReadString(item, "dump_status");
    if (report.ticket.empty()) {
      continue;
    }
    reports_.push_back(std::move(report));
  }
  std::sort(reports_.begin(), reports_.end(), [](const TrackedBugReport& a, const TrackedBugReport& b) {
    return a.submitted_at > b.submitted_at;
  });
  if (reports_.size() > kBugReportMostTrackedReports) {
    reports_.resize(kBugReportMostTrackedReports);
  }
}

bool BugReportHistory::Save() const {
  if (file_path_.empty()) {
    return false;
  }
  std::string json;
  json.reserve(64 + reports_.size() * 256);
  json += "{\"version\":1,\"reports\":[";
  for (size_t i = 0; i < reports_.size(); ++i) {
    if (i != 0) {
      json += ",";
    }
    const TrackedBugReport& r = reports_[i];
    json += "{\"ticket\":\"";
    json += JsonEscape(r.ticket);
    json += "\",\"receipt\":\"";
    json += JsonEscape(r.receipt);
    json += "\",\"client_key\":\"";
    json += JsonEscape(r.client_key);
    json += "\",\"submitted_at\":";
    json += std::to_string(r.submitted_at);
    json += ",\"description\":\"";
    json += JsonEscape(r.description);
    json += "\",\"log_file\":\"";
    json += JsonEscape(r.log_file);
    json += "\",\"launcher_version\":\"";
    json += JsonEscape(r.launcher_version);
    json += "\",\"game_build\":\"";
    json += JsonEscape(r.game_build);
    json += "\",\"title_id\":\"";
    json += JsonEscape(r.title_id);
    json += "\",\"media_id\":\"";
    json += JsonEscape(r.media_id);
    json += "\",\"runtime\":\"";
    json += JsonEscape(r.runtime);
    json += "\",\"operating_system\":\"";
    json += JsonEscape(r.operating_system);
    json += "\",\"status\":\"";
    json += JsonEscape(r.status);
    json += "\",\"status_updated_at\":";
    json += std::to_string(r.status_updated_at);
    json += ",\"fixed_version\":\"";
    json += JsonEscape(r.fixed_version);
    json += "\",\"player_message\":\"";
    json += JsonEscape(r.player_message);
    json += "\",\"test_feedback\":\"";
    json += JsonEscape(r.test_feedback);
    json += "\",\"test_feedback_revision\":";
    json += std::to_string(r.test_feedback_revision);
    json += ",\"unseen\":";
    json += r.unseen ? "true" : "false";
    json += ",\"message_unseen\":";
    json += r.message_unseen ? "true" : "false";
    json += ",\"unavailable\":";
    json += r.unavailable ? "true" : "false";
    json += ",\"has_dump\":";
    json += r.has_dump ? "true" : "false";
    json += ",\"dump_file\":\"";
    json += JsonEscape(r.dump_file);
    json += "\",\"dump_bytes\":";
    json += std::to_string(r.dump_bytes);
    json += ",\"dump_status\":\"";
    json += JsonEscape(r.dump_status);
    json += "\"}";
  }
  json += "]}";

  std::error_code ec;
  if (!file_path_.has_parent_path()) {
    return false;
  }
  fs::create_directories(file_path_.parent_path(), ec);
  if (ec) {
    return false;
  }
  fs::path temp = file_path_;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return false;
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    out.flush();
    if (!out) {
      return false;
    }
  }
  std::error_code ren_ec;
  fs::rename(temp, file_path_, ren_ec);
  return !ren_ec;
}

std::optional<TrackedBugReport> ParseBugReportSubmission(std::string_view body,
                                                         const BugReportPayload& payload) {
  const auto root = trg::update::json::Parse(body);
  if (!root || !root->IsObject()) return std::nullopt;
  TrackedBugReport report;
  report.ticket = ReadString(*root, "ticket");
  report.receipt = ReadString(*root, "receipt");
  report.submitted_at = ReadInt(*root, "submitted_at");
  constexpr std::string_view alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  if (!report.ticket.starts_with("CDN-") || report.ticket.size() != 10 ||
      std::string_view(report.ticket).substr(4).find_first_not_of(alphabet) != std::string_view::npos ||
      report.receipt.empty() || report.receipt != payload.receipt || report.submitted_at <= 0) {
    return std::nullopt;
  }
  report.client_key = payload.client_key;
  report.description = payload.description;
  report.log_file = payload.log_file;
  report.launcher_version = payload.launcher_version;
  report.game_build = payload.game_build;
  report.title_id = payload.title_id;
  report.media_id = payload.media_id;
  report.runtime = payload.runtime;
  report.operating_system = payload.operating_system;
  report.status_updated_at = report.submitted_at;
  report.has_dump = payload.has_dump;
  report.dump_file = payload.dump_file;
  report.dump_bytes = payload.dump_bytes;
  report.dump_status = payload.has_dump ? "uploading" : "none";
  return report;
}

bool ApplyBugReportStatus(TrackedBugReport& report, const TrackedBugReport& update) {
  if (report.ticket != update.ticket || update.status_updated_at < report.status_updated_at) return false;
  if (update.status_updated_at > report.status_updated_at) {
    report.unseen |= update.status != report.status || update.fixed_version != report.fixed_version;
    report.message_unseen |= !update.player_message.empty() && update.player_message != report.player_message;
  }
  report.status = update.status;
  report.status_updated_at = update.status_updated_at;
  report.fixed_version = update.fixed_version;
  report.player_message = update.player_message;
  if (update.status == "awaiting_player_test" && update.test_feedback_revision >= report.test_feedback_revision) {
    report.test_feedback = update.test_feedback;
    report.test_feedback_revision = update.test_feedback_revision;
  }
  if (!update.dump_status.empty()) report.dump_status = update.dump_status;
  return report.unseen || report.message_unseen;
}

void BugReportHistory::Upsert(const TrackedBugReport& report) {
  reports_.erase(std::remove_if(reports_.begin(), reports_.end(),
                                [&](const TrackedBugReport& r) {
                                  return r.ticket == report.ticket ||
                                         (!report.client_key.empty() && r.client_key == report.client_key);
                                }),
                 reports_.end());
  reports_.insert(reports_.begin(), report);
  std::sort(reports_.begin(), reports_.end(), [](const TrackedBugReport& a, const TrackedBugReport& b) {
    return a.submitted_at > b.submitted_at;
  });
  if (reports_.size() > kBugReportMostTrackedReports) {
    reports_.resize(kBugReportMostTrackedReports);
  }
}

bool BugReportHistory::Remove(std::string_view ticket) {
  const auto before = reports_.size();
  reports_.erase(std::remove_if(reports_.begin(), reports_.end(),
                                [&](const TrackedBugReport& r) { return r.ticket == ticket; }),
                 reports_.end());
  return reports_.size() != before;
}

fs::path CrashDumpPathForLog(const fs::path& log_path, int attempt) {
  const std::string session = SessionStemFromArtifact(log_path.filename().string());
  fs::path stem = log_path.parent_path() / (session.empty() ? log_path.stem() : fs::path(session));
  if (attempt <= 1) {
    stem += ".dmp";
  } else {
    stem += "_" + std::to_string(attempt) + ".dmp";
  }
  return stem;
}

CrashDumpCheck ValidateCrashDumpForLog(const fs::path& log_path, const fs::path& dump_path) {
  CrashDumpCheck check;
  if (log_path.empty() || dump_path.empty()) {
    check.reason = "missing";
    return check;
  }
  std::error_code ec;
  if (!fs::is_regular_file(fs::symlink_status(dump_path, ec)) || ec) {
    check.reason = "not_a_file";
    return check;
  }
  // The dump must share the log's session stem: "<log stem>.dmp" or "<log stem>_<attempt>.dmp".
  const std::string stem = SessionStemFromArtifact(log_path.filename().string());
  const std::string dump = dump_path.stem().string();
  const std::string prefix = stem + "_";
  const bool associated = !stem.empty() && dump_path.extension() == ".dmp" &&
      log_path.lexically_normal().parent_path() == dump_path.lexically_normal().parent_path() &&
      (dump == stem || (dump.starts_with(prefix) &&
                        NumberedLogSequence(std::string_view(dump).substr(prefix.size())) > 1));
  if (!associated) {
    check.reason = "not_this_log";
    return check;
  }
  const uintmax_t size = fs::file_size(dump_path, ec);
  if (ec) {
    check.reason = "missing";
    return check;
  }
  if (size == 0) {
    check.reason = "empty";
    return check;
  }
  if (size > kBugReportDumpMaxBytes) {
    check.reason = "too_large";
    return check;
  }
  if (size < kBugReportDumpMinBytes) {
    check.reason = "not_a_dump";
    return check;
  }
  std::ifstream in(dump_path, std::ios::binary);
  if (!in) {
    check.reason = "missing";
    return check;
  }
  char magic[4] = {0, 0, 0, 0};
  in.read(magic, sizeof(magic));
  if (in.gcount() != 4 || magic[0] != 'M' || magic[1] != 'D' || magic[2] != 'M' || magic[3] != 'P') {
    check.reason = "not_a_dump";
    return check;
  }
  check.ok = true;
  check.bytes = static_cast<uint64_t>(size);
  return check;
}

}  // namespace crackdown
