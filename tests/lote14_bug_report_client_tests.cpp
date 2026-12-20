// Headless tests for the player-facing Bug Report client logic: exact payload/preview parity, private receipts, the
// local private history and crash dump validation. No network, no window. Run: crackdown_lote14_bug_report_client_tests

#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "launcher_bug_report_client.h"
#include "service_endpoints.h"
#include "test_isolation.h"
#include "updater/json.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

namespace fs = std::filesystem;
using crackdown::BugReportPayload;
using crackdown::TrackedBugReport;

BugReportPayload SamplePayload() {
  BugReportPayload p;
  p.description = "The game froze on the title screen";
  p.launcher_version = "0.0.1";
  p.game_build = "Xbox 360 (4D5307DC) - Title Update 6";
  p.title_id = "4D5307DC";
  p.media_id = "1A2B3C4D";
  p.runtime = "ReXGlue 0.10.0 / 1A913E83236B";
  p.operating_system = "Windows 11 (build 26200)";
  p.log_file = "crackdown_20261127-202020-p7777-face.log";
  p.log_clipped = false;
  p.log_text = "Launcher: starting the game\nRuntime: guest thread 'guest' created\n";
  return p;
}

void TestPayloadAndPreviewParity() {
  std::printf("payload and preview are the same content\n");
  const BugReportPayload p = SamplePayload();
  const std::string json = crackdown::BuildBugReportJson(p);
  const std::string preview = crackdown::BugReportPreviewText(p);

  std::string error;
  const auto root = trg::update::json::Parse(json, &error);
  CHECK(root.has_value());
  CHECK(error.empty());
  const auto& obj = root->AsObject();
  CHECK(obj.at("description").AsString() == p.description);
  CHECK(obj.at("launcher_version").AsString() == p.launcher_version);
  CHECK(obj.at("game_build").AsString() == p.game_build);
  CHECK(obj.at("title_id").AsString() == p.title_id);
  CHECK(obj.at("media_id").AsString() == p.media_id);
  CHECK(obj.at("runtime").AsString() == p.runtime);
  CHECK(obj.at("operating_system").AsString() == p.operating_system);
  CHECK(obj.at("log_file").AsString() == p.log_file);
  CHECK(obj.at("log_clipped").AsString() == "no");
  CHECK(obj.at("log_text").AsString() == p.log_text);
  CHECK(obj.find("dump_file") == obj.end());

  // The preview shows the same sanitized log and never a receipt.
  CHECK(preview.find(p.log_text) != std::string::npos);
  CHECK(preview.find(p.description) != std::string::npos);
  CHECK(preview.find("receipt") == std::string::npos);
}

void TestJsonEscaping() {
  std::printf("json escaping round-trips control and quote characters\n");
  BugReportPayload p = SamplePayload();
  p.description = "quote \" and backslash \\ and tab\tend";
  p.log_text = "line1\nline2\twith tab\n";
  const std::string json = crackdown::BuildBugReportJson(p);
  std::string error;
  const auto root = trg::update::json::Parse(json, &error);
  CHECK(root.has_value());
  CHECK(root->AsObject().at("description").AsString() == p.description);
  CHECK(root->AsObject().at("log_text").AsString() == p.log_text);
}

void TestDescriptionValidation() {
  std::printf("description validation matches the worker bounds\n");
  std::string reason;
  CHECK(!crackdown::ValidateBugReportDescription("", &reason) && reason == "empty");
  CHECK(!crackdown::ValidateBugReportDescription("short", &reason) && reason == "too_short");
  CHECK(crackdown::ValidateBugReportDescription("a long enough description", &reason));
  const std::string too_long(crackdown::kBugReportDescriptionMaxChars + 1, 'x');
  CHECK(!crackdown::ValidateBugReportDescription(too_long, &reason) && reason == "too_large");
  // Code-point counting, not bytes: 10 accented characters are 20 UTF-8 bytes but 10 chars.
  CHECK(crackdown::ValidateBugReportDescription("áéíóúàèìòù", &reason));
}

void TestReceiptGeneration() {
  std::printf("receipts are 64 hex chars and unique\n");
  const std::string a = crackdown::GenerateBugReportReceipt();
  const std::string b = crackdown::GenerateBugReportReceipt();
  CHECK(a.size() == crackdown::kBugReportReceiptHexDigits);
  CHECK(b.size() == crackdown::kBugReportReceiptHexDigits);
  bool hex = true;
  for (const char c : a) {
    hex = hex && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
  }
  CHECK(hex);
  CHECK(a != b);
}

void TestHistoryRoundTrip(const fs::path& root) {
  std::printf("history persists, reloads and preserves receipts\n");
  const fs::path file = root / "bug_reports.json";
  {
    crackdown::BugReportHistory history(file);
    history.Load();
    CHECK(history.reports().empty());

    TrackedBugReport r;
    r.ticket = "CDN-ABC234";
    r.receipt = crackdown::GenerateBugReportReceipt();
    r.submitted_at = 1700000000000;
    r.description = "froze";
    r.log_file = "crackdown_20261127-202020-p7777-face.log";
    r.launcher_version = "0.0.1";
    r.game_build = "TU6";
    r.status = "new";
    r.status_updated_at = 1700000000000;
    history.Upsert(r);
    CHECK(history.Save());
    CHECK(fs::is_regular_file(file));
  }
  {
    crackdown::BugReportHistory history(file);
    history.Load();
    CHECK(history.reports().size() == 1);
    CHECK(history.reports()[0].ticket == "CDN-ABC234");
    CHECK(history.reports()[0].receipt.size() == 64);
    CHECK(history.reports()[0].status == "new");
  }
}

void TestHistoryDamagedAndLegacy(const fs::path& root) {
  std::printf("a damaged history is set aside; an older schema loads with defaults\n");
  const fs::path damaged = root / "damaged.json";
  {
    std::ofstream out(damaged, std::ios::binary | std::ios::trunc);
    out << "{ this is not json";
  }
  {
    crackdown::BugReportHistory history(damaged);
    history.Load();
    CHECK(history.reports().empty());
    CHECK(fs::is_regular_file(fs::path(damaged.string() + ".damaged")));
  }
  const fs::path legacy = root / "legacy.json";
  {
    std::ofstream out(legacy, std::ios::binary | std::ios::trunc);
    out << "{\"version\":1,\"reports\":[{\"ticket\":\"CDN-OLD123\",\"receipt\":\""
        << crackdown::GenerateBugReportReceipt() << "\",\"submitted_at\":1,\"description\":\"old\"}]}";
  }
  {
    crackdown::BugReportHistory history(legacy);
    history.Load();
    CHECK(history.reports().size() == 1);
    CHECK(history.reports()[0].status == "new");  // default applied
    CHECK(history.reports()[0].log_file.empty());
  }
}

void TestHistoryRemoveAndCap(const fs::path& root) {
  std::printf("remove is local-only and the history is capped\n");
  const fs::path file = root / "cap.json";
  crackdown::BugReportHistory history(file);
  static constexpr char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  for (size_t i = 0; i < crackdown::kBugReportMostTrackedReports + 10; ++i) {
    TrackedBugReport r;
    std::string code(6, 'A');
    size_t n = i;
    for (int j = 5; j >= 0; --j) {
      code[size_t(j)] = kAlphabet[n & 31u];
      n >>= 5;
    }
    r.ticket = "CDN-" + code;
    r.receipt = crackdown::GenerateBugReportReceipt();
    r.submitted_at = static_cast<int64_t>(i);
    history.Upsert(r);
  }
  CHECK(history.reports().size() == crackdown::kBugReportMostTrackedReports);
  const std::string victim = history.reports()[0].ticket;
  CHECK(history.Remove(victim));
  CHECK(!history.Remove(victim));
  CHECK(history.reports().size() == crackdown::kBugReportMostTrackedReports - 1);
}

void TestCrashDumpValidation(const fs::path& root) {
  std::printf("crash dump validation checks magic, size and log association\n");
  const fs::path log = root / "crackdown_20261127-202020-p7777-face.log";
  {
    std::ofstream out(log, std::ios::binary);
    out << "log";
  }
  const fs::path good = root / "crackdown_20261127-202020-p7777-face.dmp";
  {
    std::ofstream out(good, std::ios::binary | std::ios::trunc);
    char header[64] = {'M', 'D', 'M', 'P'};
    out.write(header, sizeof(header));
  }
  auto check = crackdown::ValidateCrashDumpForLog(log, good);
  CHECK(check.ok);
  CHECK(check.bytes == 64);

  const fs::path bad = root / "crackdown_20261127-202020-p7777-face_2.dmp";
  {
    std::ofstream out(bad, std::ios::binary | std::ios::trunc);
    out << "not a dump at all, definitely not";
  }
  check = crackdown::ValidateCrashDumpForLog(log, bad);
  CHECK(!check.ok);
  CHECK(check.reason == "not_a_dump");

  const fs::path unrelated = root / "crackdown_20200101-000000-p1-dead.dmp";
  {
    std::ofstream out(unrelated, std::ios::binary | std::ios::trunc);
    const char header[8] = {'M', 'D', 'M', 'P', 0, 0, 0, 0};
    out.write(header, sizeof(header));
  }
  check = crackdown::ValidateCrashDumpForLog(log, unrelated);
  CHECK(!check.ok);
  CHECK(check.reason == "not_this_log");

  const fs::path empty = root / "crackdown_20261127-202020-p7777-face_3.dmp";
  { std::ofstream out(empty, std::ios::binary); }
  check = crackdown::ValidateCrashDumpForLog(log, empty);
  CHECK(!check.ok);
  CHECK(check.reason == "empty");

  check = crackdown::ValidateCrashDumpForLog(log, root / "does_not_exist.dmp");
  CHECK(!check.ok);
  CHECK(check.reason == "not_a_file");

  // The derived path for attempt 1 and attempt 2.
  CHECK(crackdown::CrashDumpPathForLog(log, 1).filename().string() == "crackdown_20261127-202020-p7777-face.dmp");
  CHECK(crackdown::CrashDumpPathForLog(log, 2).filename().string() == "crackdown_20261127-202020-p7777-face_2.dmp");

  // Numbered log and paired crash dump association.
  const fs::path numbered_log = root / "crackdown_001.log";
  {
    std::ofstream out(numbered_log, std::ios::binary);
    out << "log";
  }
  const fs::path numbered_dump = root / "crackdown_001.dmp";
  {
    std::ofstream out(numbered_dump, std::ios::binary | std::ios::trunc);
    char header[64] = {'M', 'D', 'M', 'P'};
    out.write(header, sizeof(header));
  }
  const auto numbered_check = crackdown::ValidateCrashDumpForLog(numbered_log, numbered_dump);
  CHECK(numbered_check.ok && numbered_check.bytes == 64);
  CHECK(crackdown::CrashDumpPathForLog(numbered_log, 1).filename().string() == "crackdown_001.dmp");
  CHECK(crackdown::CrashDumpPathForLog(numbered_log, 2).filename().string() == "crackdown_001_2.dmp");
}

void TestDumpInPayload() {
  std::printf("an attached dump is announced by name and size only\n");
  BugReportPayload p = SamplePayload();
  p.has_dump = true;
  p.dump_file = "crackdown_20261127-202020-p7777-face.dmp";
  p.dump_bytes = 12345;
  const std::string json = crackdown::BuildBugReportJson(p);
  std::string error;
  const auto root = trg::update::json::Parse(json, &error);
  CHECK(root.has_value());
  CHECK(root->AsObject().at("dump_file").AsString() == p.dump_file);
  CHECK(root->AsObject().at("dump_bytes").AsNumber() == 12345);
  const std::string preview = crackdown::BugReportPreviewText(p);
  CHECK(preview.find("12345 bytes") != std::string::npos);
  CHECK(preview.find("process memory") != std::string::npos);
}

void TestLargeDiagnosticPreserved() {
  std::printf("a structured diagnostic larger than 8 KB survives serialization in full\n");
  BugReportPayload p = SamplePayload();
  p.log_file = "crackdown_20261127-202020-p7777-face.log";
  std::string diagnostic = "BUILD DIAGNOSTIC BEGIN\n";
  diagnostic += "executable_sha256: ";
  diagnostic += std::string(64, 'a');
  diagnostic += "\ntitle_id: 4D5307DC\nmedia_id: 1A2B3C4D\n";
  for (int i = 0; i < 400; ++i) {
    diagnostic += "import_" + std::to_string(i) + ": 0x" + std::to_string(0x82000000u + i) + "\n";
  }
  diagnostic += "conclusion: unsupported build\nBUILD DIAGNOSTIC END\n";
  CHECK(diagnostic.size() > 8 * 1024);
  p.log_text = diagnostic;
  p.log_clipped = false;

  const std::string json = crackdown::BuildBugReportJson(p);
  std::string error;
  const auto root = trg::update::json::Parse(json, &error);
  CHECK(root.has_value());
  CHECK(root->AsObject().at("log_text").AsString() == diagnostic);
  CHECK(root->AsObject().at("log_text").AsString().size() > 8 * 1024);
  CHECK(root->AsObject().at("log_clipped").AsString() == "no");
  CHECK(diagnostic.find("executable_sha256") != std::string::npos);
  CHECK(diagnostic.find("conclusion: unsupported build") != std::string::npos);
}

void TestClientIdempotencyFields(const fs::path& dir) {
  std::printf("the client names its own idempotency key and receipt, persisted with the report\n");
  BugReportPayload p = SamplePayload();
  p.client_key = crackdown::GenerateBugReportClientKey();
  p.receipt = crackdown::GenerateBugReportReceipt();
  CHECK(p.client_key.size() == 64);
  CHECK(p.receipt.size() == 64);
  CHECK(p.client_key != p.receipt);

  const std::string json = crackdown::BuildBugReportJson(p);
  std::string error;
  const auto root = trg::update::json::Parse(json, &error);
  CHECK(root.has_value());
  CHECK(root->AsObject().at("client_key").AsString() == p.client_key);
  CHECK(root->AsObject().at("receipt").AsString() == p.receipt);

  const fs::path file = dir / "idempotency_reports.json";
  {
    crackdown::BugReportHistory history(file);
    TrackedBugReport report;
    report.ticket = "CDN-ABC234";
    report.receipt = p.receipt;
    report.client_key = p.client_key;
    report.description = p.description;
    report.log_file = p.log_file;
    report.status = "sending";
    history.Upsert(report);
    CHECK(history.Save());
  }
  {
    crackdown::BugReportHistory history(file);
    history.Load();
    CHECK(history.reports_const().size() == 1);
    CHECK(history.reports_const()[0].client_key == p.client_key);
    CHECK(history.reports_const()[0].receipt == p.receipt);
    CHECK(history.reports_const()[0].status == "sending");
  }
}

void TestBugReportUiAvoidsGImGuiHelpers() {
  std::printf("launcher bug report UI avoids imgui_internal inline helpers that reference GImGui\n");
  const fs::path repo = crackdown::test_isolation::RepoRootFromSrcDir();
  const fs::path files[] = {repo / "src" / "launcher_bug_report_ui.h", repo / "src" / "launcher.cpp"};
  for (const fs::path& file : files) {
    std::ifstream in(file, std::ios::binary);
    CHECK(in.good());
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(!content.empty());
    CHECK(content.find("ImGui::GetActiveID(") == std::string::npos);
    CHECK(content.find("ImGui::GetCurrentWindow(") == std::string::npos);
    CHECK(content.find("ImGui::GetCurrentWindowRead(") == std::string::npos);
    CHECK(content.find("GImGui->") == std::string::npos);
    CHECK(content.find("*GImGui") == std::string::npos);
  }
  std::ifstream ui_in(repo / "src" / "launcher_bug_report_ui.h", std::ios::binary);
  const std::string ui_content((std::istreambuf_iterator<char>(ui_in)), std::istreambuf_iterator<char>());
  CHECK(ui_content.find("ImGui::GetCurrentContext()") != std::string::npos);
}

// The Worker needs Node.js 22.13 or newer (server/crackdown/package.json). Empty when this Node.js can run the integration
// test, otherwise why it cannot.
std::string NodeJsProblem() {
#if defined(_WIN32)
  FILE* pipe = _popen("node --version 2>NUL", "r");
#else
  FILE* pipe = popen("node --version 2>/dev/null", "r");
#endif
  if (!pipe) {
    return "node cannot be started";
  }
  char text[64] = {};
  const bool read = std::fgets(text, sizeof(text), pipe) != nullptr;
#if defined(_WIN32)
  const int status = _pclose(pipe);
#else
  const int status = pclose(pipe);
#endif
  if (!read || status != 0) {
    return "node is not on PATH";
  }
  int major = 0;
  int minor = 0;
  const char* const end = text + std::strlen(text);
  const auto major_result = std::from_chars(text[0] == 'v' ? text + 1 : end, end, major);
  const bool dotted = text[0] == 'v' && major_result.ec == std::errc() && major_result.ptr < end && *major_result.ptr == '.';
  if (!dotted || std::from_chars(major_result.ptr + 1, end, minor).ec != std::errc()) {
    return std::string("node reported an unreadable version: ") + text;
  }
  if (major < 22 || (major == 22 && minor < 13)) {
    return "node " + std::string(text, text + std::strcspn(text, "\r\n")) + " is older than 22.13";
  }
  return {};
}

bool TestClientWorkerProtocolIntegration(const fs::path& temp_dir) {
  if (const std::string problem = NodeJsProblem(); !problem.empty()) {
    std::printf("BLOCKED: the Worker protocol integration test needs Node.js 22.13 or newer: %s\n", problem.c_str());
    return false;
  }
  const fs::path repo = crackdown::test_isolation::RepoRootFromSrcDir();
  const fs::path script = repo / "server" / "crackdown" / "test" / "client_integration.mjs";
  const std::pair<std::string, std::string> cases[] = {
      {"crackdown_001.log", "crackdown_001.dmp"},
      {"crackdown_20261201-120000-p9999-a1b2.log", "crackdown_20261201-120000-p9999-a1b2.dmp"},
  };
  int index = 0;
  for (const auto& [log_name, dump_name] : cases) {
    crackdown::BugReportPayload payload;
    payload.description = "Synthetic integration test report for protocol parity";
    payload.launcher_version = "0.0.1";
    payload.game_build = "Xbox 360 (4D5307DC) - Original (TU0)";
    payload.title_id = "4D5307DC";
    payload.media_id = "1A913E83";
    payload.runtime = "ReXGlue SDK test";
    payload.operating_system = "Windows 11";
    payload.log_file = log_name;
    payload.log_clipped = false;
    payload.log_text = "Launcher: synthetic integration test log\n";
    payload.has_dump = true;
    payload.dump_file = dump_name;
    payload.dump_bytes = 64;
    payload.client_key = crackdown::GenerateBugReportClientKey();
    payload.receipt = crackdown::GenerateBugReportReceipt();

    const std::string json = crackdown::BuildBugReportJson(payload);
    const fs::path payload_file = temp_dir / ("synthetic_payload_" + std::to_string(index++) + ".json");
    {
      std::ofstream out(payload_file, std::ios::binary);
      out << json;
    }
    const std::string cmd = "node \"" + script.string() + "\" \"" + payload_file.string() + "\"";
    CHECK(std::system(cmd.c_str()) == 0);
  }
  return true;
}

}  // namespace

int main() {
  auto temp = crackdown::test_isolation::IsolatedTempDir::Create("crackdown_lote14_client", crackdown::test_isolation::RepoRootFromSrcDir());
  if (!temp.ok()) {
    std::printf("BLOCKED: isolated temp directory unavailable: %s\n", temp.error().c_str());
    return crackdown::test_isolation::kBlockedExitCode;
  }

  constexpr std::string_view kEndpoint = "https://crackdown.saulobenigno.workers.dev";
  CHECK(std::string_view(crackdown::kDefaultBugReportEndpoint) == kEndpoint);
  CHECK(crackdown::ResolveBugReportEndpoint({}) == kEndpoint);
  CHECK(crackdown::ResolveBugReportEndpoint("   \t\r\n ") == kEndpoint);
  CHECK(crackdown::ResolveBugReportEndpoint("https://crackdown-bug-reports.saulobenigno.workers.dev/") == kEndpoint);
  CHECK(crackdown::ResolveBugReportEndpoint(" HTTPS://x") != kEndpoint);
  CHECK(crackdown::IsRetiredServiceUrl("wss://CRACKDOWN-LOBBY.saulobenigno.workers.dev:443/"));
  CHECK(crackdown::IsRetiredServiceUrl("https://crackdown-bug-reports.saulobenigno.workers.dev./v1/reports"));
  CHECK(!crackdown::IsRetiredServiceUrl("wss://crackdown.saulobenigno.workers.dev/"));
  CHECK(!crackdown::IsRetiredServiceUrl("http://127.0.0.1:8787"));
  CHECK(!crackdown::IsRetiredServiceUrl("https://crackdown-lobby.saulobenigno.workers.dev.example.invalid"));
  CHECK(!crackdown::IsRetiredServiceUrl({}));
  CHECK(crackdown::ResolveBugReportEndpoint({}, "").empty());
  CHECK(crackdown::ResolveBugReportEndpoint({}, "https://example.invalid/") == "https://example.invalid");
  CHECK(crackdown::ResolveBugReportEndpoint("http://127.0.0.1:8787/", "https://example.invalid") ==
        "http://127.0.0.1:8787");
  CHECK(crackdown::ResolveBugReportEndpoint("http://example.invalid").empty());
  CHECK(crackdown::BugReportSendEnabled(crackdown::ResolveBugReportEndpoint({}), false));
  CHECK(!crackdown::BugReportSendEnabled(crackdown::ResolveBugReportEndpoint({}), true));
  CHECK(!crackdown::BugReportSendEnabled({}, false));
  TestPayloadAndPreviewParity();
  TestJsonEscaping();
  TestDescriptionValidation();
  TestReceiptGeneration();
  TestHistoryRoundTrip(temp.path());
  TestHistoryDamagedAndLegacy(temp.path());
  TestHistoryRemoveAndCap(temp.path());
  TestCrashDumpValidation(temp.path());
  TestDumpInPayload();
  TestLargeDiagnosticPreserved();
  TestClientIdempotencyFields(temp.path());
  TestBugReportUiAvoidsGImGuiHelpers();
  const bool ran_worker_integration = TestClientWorkerProtocolIntegration(temp.path());

  CHECK(temp.SafeCleanup());

  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  if (g_failures != 0) {
    return 1;
  }
  if (!ran_worker_integration) {
    return crackdown::test_isolation::kBlockedExitCode;
  }
  return 0;
}
