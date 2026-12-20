// Lote 9 launcher parity tests: embedded sidebar icons at physical DPI sizes, EN/pt-BR localization,
// Bug Report sanitization & formatting, and TRG Launcher patch stack presence.

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "check.h"
#include "build_diagnostics.h"
#include "hang_report.h"
#include "language_setting.h"
#include "launcher_bug_report.h"
#include "launcher_l10n.h"
#include "launcher_pages.h"
#include "page_icons.h"

namespace {

void TestPageIconsAtPhysicalDpiSizes() {
  // 21px @ 100%, 32px @ 150%, 47px @ 225% (matching trg::layout::kSidebarIcon = 21).
  const int sizes[] = {21, 32, 47};
  CHECK(crackdown::PageIconAssets().size() == crackdown::kLauncherPageOrder.size());
  for (const crackdown::LauncherPage page : crackdown::kLauncherPageOrder) {
    CHECK(crackdown::FindPageIcon(page) != nullptr);
    for (const int px : sizes) {
      const std::vector<uint8_t> rgba = crackdown::RenderPageIcon(page, px);
      CHECK(rgba.size() == size_t(px) * size_t(px) * 4);
      int non_zero_alpha = 0;
      bool all_white_rgb = true;
      for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        if (rgba[i] != 255 || rgba[i + 1] != 255 || rgba[i + 2] != 255) {
          all_white_rgb = false;
        }
        if (rgba[i + 3] > 0) {
          ++non_zero_alpha;
        }
      }
      CHECK(all_white_rgb);
      CHECK(non_zero_alpha > px);  // visible icon artwork
    }
  }
}

void TestLocalizationEnAndPtBr() {
  crackdown::SetActiveLanguage("fr-FR");
  CHECK(!crackdown::PortugueseBrazilSelected());
  crackdown::SetActiveLanguage("en-US");
  CHECK(!crackdown::PortugueseBrazilSelected());
  CHECK(std::string(crackdown::Tr("Play")) == "Play");
  CHECK(std::string(crackdown::Tr("Bug Report")) == "Bug Report");
  CHECK(std::string(crackdown::Tr("Sponsor on GitHub")) == "Sponsor on GitHub");

  crackdown::SetActiveLanguage("pt-BR");
  CHECK(crackdown::PortugueseBrazilSelected());
  CHECK(std::string(crackdown::Tr("Language")) == "Idioma");
  CHECK(std::string(crackdown::Tr("English")) == "Ingl\xC3\xAAs");
  CHECK(crackdown::TrFormat("Display %s (primary)", {"2"}) == "Tela 2 (principal)");
  CHECK(crackdown::TrFormat("Configured GPU (%s) is unavailable; using %s until you select another card.", {"A", "B"}) ==
        "A GPU configurada (A) n\xC3\xA3o est\xC3\xA1 dispon\xC3\xADvel; usando B at\xC3\xA9 voc\xC3\xAA escolher outra placa.");
  CHECK(crackdown::TrFormat("Untranslated %s", {"x"}) == "Untranslated x");
  {
    const char* expected[] = {"Ingl\xC3\xAAs", "Portugu\xC3\xAAs Brasil", "Alem\xC3\xA3o", "Chin\xC3\xAAs (Tradicional)",
                              "Coreano", "Espanhol (Am\xC3\xA9rica Latina)", "Espanhol (Espanha)", "Franc\xC3\xAAs",
                              "H\xC3\xBAngaro", "Italiano", "Japon\xC3\xAAs", "Polon\xC3\xAAs", "Tcheco"};
    const auto order = crackdown::LanguageMenuOrder([](const char* label) { return crackdown::Tr(label); });
    CHECK(std::size(expected) == order.size());
    for (size_t i = 0; i < order.size(); ++i) {
      CHECK(std::string(crackdown::Tr(order[i]->label)) == expected[i]);
    }
  }
  CHECK(std::string(crackdown::Tr("Play")) == "Jogar");
  CHECK(std::string(crackdown::Tr("Cheats are disabled while Online Play is enabled")) ==
        "As trapa\xC3\xA7""as ficam desativadas enquanto o jogo online est\xC3\xA1 ativado");
  for (const char* shown : {"The latest release has no package for this system yet.", "The update download failed.",
                            "The downloaded update does not match its SHA-256 checksum.",
                            "curl is needed to download. Install it with your package manager."}) {
    CHECK(std::string(crackdown::Tr(shown)) != shown);
  }
  CHECK(std::string(crackdown::Tr("Save")) == "Salvar");
  CHECK(std::string(crackdown::Tr("Quit")) == "Sair");
  CHECK(std::string(crackdown::Tr("Bug Report")) == "Reportar Bug");
  CHECK(std::string(crackdown::Tr("Sponsor on GitHub")) == "Apoiar no GitHub");
  CHECK(std::string(crackdown::Tr("Open user folder")) == "Abrir pasta do usu\xC3\xA1rio");
  CHECK(std::string(crackdown::Tr("Current session \xC2\xB7 Launcher + gameplay")) ==
        "Sess\xC3\xA3o atual \xC2\xB7 Launcher + jogo");
  CHECK(std::string(crackdown::Tr("Untranslated sentinel string")) == "Untranslated sentinel string");
  CHECK(std::string(crackdown::Tr("Korean")) == "Coreano");
  CHECK(std::string(crackdown::Tr("Chinese (Traditional)")) == "Chin\xC3\xAAs (Tradicional)");
  CHECK(std::string(crackdown::Tr(crackdown::kLanguageHelp)) != crackdown::kLanguageHelp);

  crackdown::SetActiveLanguage("en-US");
  CHECK(!crackdown::PortugueseBrazilSelected());
  CHECK(std::string(crackdown::Tr("Korean")) == "Korean");
  CHECK(crackdown::TrFormat("Display %s (primary)", {"2"}) == "Display 2 (primary)");
  CHECK(std::string(crackdown::Tr(crackdown::kLanguageHelp)) == crackdown::kLanguageHelp);
}

void TestBugReportSanitizationAndDiscovery() {
  check::TempDir temp;
  const std::filesystem::path logs_dir = temp.path() / "logs";
  const std::filesystem::path fake_repo = temp.path() / "repo_root";
  std::filesystem::create_directories(logs_dir);

  const std::filesystem::path log1 = logs_dir / "crackdown_001.log";
  check::WriteText(log1,
                   "Start from " + fake_repo.string() + "\\crackdown.exe\n"
                   "User profile C:\\Users\\Alice\\Documents\\save.bin\n"
                   "Linux home /home/alice/.config/crackdown\n"
                   "Error: test diagnostic line\n");

  const auto active = logs_dir / "crackdown_20261127-201530-p1234-a1b2.log";
  const auto supplied_launcher = logs_dir / "crackdown_20261201-152834-p28100-3039.log";
  constexpr std::string_view launcher_only =
      "Runtime initialized\n"
      "Internal render resolution: 1920x1080\n"
      "Launcher shown after the runtime\n"
      "Launcher startup: window revealed after first presented frame\n"
      "Launcher perf\n"
      "Window closing, hard-exiting process\n";
  check::WriteText(active, launcher_only);
  check::WriteText(supplied_launcher, launcher_only);
  std::filesystem::last_write_time(supplied_launcher, std::filesystem::last_write_time(log1) + std::chrono::seconds(30));
  const auto launcher_logs = crackdown::DiscoverBugReportLogs(logs_dir, active);
  CHECK(launcher_logs.size() == 3);
  if (launcher_logs.size() == 3) {
    CHECK(launcher_logs[0].role == crackdown::LogRole::kCurrentLauncher);
    CHECK(launcher_logs[1].path == supplied_launcher);
    CHECK(launcher_logs[1].role == crackdown::LogRole::kLauncher);
    CHECK(launcher_logs[2].role == crackdown::LogRole::kLauncher);
    CHECK(crackdown::DefaultBugReportLog(launcher_logs) == 1);
  }

  const auto older_played = logs_dir / "crackdown_001_old_play_check.log";
  (void)older_played;
  check::WriteText(log1,
                   "Start from " + fake_repo.string() + "\\crackdown.exe\n"
                   "User profile C:\\Users\\Alice\\Documents\\save.bin\n"
                   "Linux home /home/alice/.config/crackdown\n"
                   "Gameplay: guest main thread starting\n"
                   "Error: test diagnostic line\n");
  const auto played = logs_dir / "crackdown_002.log";
  check::WriteText(played, std::string(launcher_only) + std::string(150000, 'x') +
                              "\nGameplay: guest main thread starting\n" + std::string(150000, 'x'));

  std::filesystem::last_write_time(played, std::filesystem::last_write_time(supplied_launcher) + std::chrono::minutes(1));
  const auto found = crackdown::DiscoverBugReportLogs(logs_dir, active);
  CHECK(found.size() == 4);
  if (found.size() != 4) return;
  CHECK(found[0].role == crackdown::LogRole::kCurrentLauncher);
  const auto& chosen = found[crackdown::DefaultBugReportLog(found)];
  CHECK(chosen.path == played);
  CHECK(chosen.role == crackdown::LogRole::kLastGameplay);
  CHECK(chosen.bytes == std::filesystem::file_size(played));
  CHECK(chosen.written > 0);
  const auto older_entry = std::ranges::find(found, log1, &crackdown::BugReportLogEntry::path);
  CHECK(older_entry != found.end() && older_entry->role == crackdown::LogRole::kGameplay);
  const auto supplied_entry = std::ranges::find(found, supplied_launcher, &crackdown::BugReportLogEntry::path);
  CHECK(supplied_entry != found.end() && supplied_entry->role == crackdown::LogRole::kLauncher);
  for (int i = 3; i < 9; ++i) {
    check::WriteText(logs_dir / ("crackdown_00" + std::to_string(i) + ".log"), "Launcher shown\n");
  }
  CHECK(crackdown::DiscoverBugReportLogs(logs_dir, active).size() == crackdown::kMostBugReportLogs);

  const auto latest_gameplay = crackdown::DiscoverBugReportLogs(logs_dir, active);
  CHECK(latest_gameplay[crackdown::DefaultBugReportLog(latest_gameplay)].path == played);
  check::WriteText(active, "Launcher shown after the runtime\nGameplay: guest main thread starting\n");
  const auto mixed = crackdown::DiscoverBugReportLogs(logs_dir, active);
  CHECK(mixed.front().role == crackdown::LogRole::kCurrentGameplay);
  CHECK(crackdown::DefaultBugReportLog(mixed) == 0);
  check::WriteText(logs_dir / "crackdown_009.log", "Runtime initialized\nSTARTUP FAILURE\n");
  const auto crashed = crackdown::DiscoverBugReportLogs(logs_dir, active, 12);
  const auto crash = std::ranges::find(crashed, "crackdown_009.log", &crackdown::BugReportLogEntry::name);
  CHECK(crash != crashed.end() && crash->crashed && crash->role == crackdown::LogRole::kLauncher);

  const std::string sanitized = crackdown::ReadSanitizedLogTail(log1, {fake_repo});
  CHECK(sanitized.find(fake_repo.string()) == std::string::npos);
  CHECK(sanitized.find("<local-path>") != std::string::npos);
  CHECK(sanitized.find("Alice") == std::string::npos);
  CHECK(sanitized.find("alice") == std::string::npos);
  CHECK(sanitized.find("C:\\Users\\<user>") != std::string::npos);
  CHECK(sanitized.find("/home/<user>") != std::string::npos);
  CHECK(sanitized.find("Error: test diagnostic line") != std::string::npos);

  const crackdown::BugReportFacts facts{"0.6.2", "Release", "TU6", "Windows", "ReXGlue SDK 0.10.0"};
  const std::string md = crackdown::FormatBugReportMarkdown(facts, log1.filename().string(), sanitized);
  CHECK(md.find("## Environment") != std::string::npos);
  CHECK(md.find("0.6.2 (Release)") != std::string::npos);
  CHECK(md.find("crackdown_001.log") != std::string::npos);
  CHECK(md.find("## Sanitized Log Excerpt") != std::string::npos);
}

void TestTrgPatchStack() {
  const std::filesystem::path patches = std::filesystem::path(CRACKDOWN_SRC_DIR).parent_path() / "patches" / "trg-launcher";
  const char* required[] = {
      "0001-hyperlinks.patch",
      "0006-ui-translator.patch",
      "0007-sponsor-link.patch",
      "0008-action-colors.patch",
      "0009-launcher-layout.patch",
      "0011-launcher-physical-scale.patch",
      "0012-launcher-ctrl-s-runtime.patch",
      "0013-sidebar-scroll.patch",
      "0014-sponsor-before-footer-note.patch",
      "0015-dynamic-render-scale.patch",
  };
  for (const char* name : required) {
    CHECK(std::filesystem::is_regular_file(patches / name));
  }
}

void TestBugReportDiagnosticBlockRetrieval() {
  check::TempDir temp;
  const std::filesystem::path log = temp.path() / "session.log";
  const std::filesystem::path fake_repo = temp.path() / "repo_root";

  const std::string filler(9000, 'x');
  const std::string block = std::string(crackdown::kDiagnosticBegin) + "\n" + filler +
                            "\nSHA-256 deadbeef\nUser C:\\Users\\Bob\\save.bin\n" + crackdown::kDiagnosticEnd;
  const std::string trailing(2000, 't');
  check::WriteText(log, "pre\n" + block + "\n" + trailing + "\n");

  const std::string retrieved = crackdown::ReadLatestDiagnosticBlock(log, {fake_repo});
  CHECK(!retrieved.empty());
  CHECK(retrieved.find(crackdown::kDiagnosticBegin) != std::string::npos);
  CHECK(retrieved.find(crackdown::kDiagnosticEnd) != std::string::npos);
  CHECK(retrieved.find("SHA-256 deadbeef") != std::string::npos);
  CHECK(retrieved.find(filler) != std::string::npos);  // full >8 KB block, not truncated
  CHECK(retrieved.find("Bob") == std::string::npos);   // privacy redaction inside the block
  CHECK(retrieved.find("trailing") == std::string::npos);  // later logs excluded

  // The ordinary 8 KB tail would drop the start of this block; the diagnostic reader must not.
  const std::string tail = crackdown::ReadSanitizedLogTail(log, {fake_repo});
  CHECK(tail.find(crackdown::kDiagnosticBegin) == std::string::npos);

  // The last complete block wins when several are present.
  const std::string two = block + "\nnoise\n" + block + "\n";
  check::WriteText(log, two);
  const std::string last = crackdown::ExtractLatestDiagnosticBlock(check::ReadText(log));
  CHECK(last.find(crackdown::kDiagnosticBegin) == 0);
}

}  // namespace

void TestBugReportKeepsWholeHangBlocks() {
  check::TempDir temp;
  const std::filesystem::path log = temp.path() / "crackdown_001.log";
  crackdown::HangReport report;
  report.reason = "window stopped answering";
  crackdown::HangThreadReport thread;
  thread.id = 7;
  thread.name = "UI";
  for (int i = 0; i < 48; ++i) thread.frames.push_back("00007FF600000000 crackdown!Frame" + std::to_string(i));
  for (int i = 0; i < 40; ++i) report.threads.push_back(thread);
  const std::string block = crackdown::FormatHangReport(report);
  check::WriteText(log, "start\n" + block + std::string(20000, 'x') + "\nend\n");

  const std::string text = crackdown::ReadHangReportBlocks(log, {});
  CHECK(text.find(crackdown::kHangReportBegin) != std::string::npos);
  CHECK(text.find(crackdown::kHangReportEnd) != std::string::npos);
  CHECK(text.find("Frame47") != std::string::npos);
  CHECK(text.size() >= block.size() - 2);
  CHECK(crackdown::ReadHangReportBlocks(temp.path() / "missing.log", {}).empty());
}

int main() {
  TestBugReportKeepsWholeHangBlocks();
  TestPageIconsAtPhysicalDpiSizes();
  TestLocalizationEnAndPtBr();
  TestBugReportSanitizationAndDiscovery();
  TestBugReportDiagnosticBlockRetrieval();
  TestTrgPatchStack();
  return check::Finish("lote9_launcher_parity_tests");
}
