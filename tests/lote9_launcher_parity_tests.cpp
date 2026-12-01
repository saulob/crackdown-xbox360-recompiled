// Lote 9 launcher parity tests: embedded sidebar icons at physical DPI sizes, EN/pt-BR localization,
// Bug Report sanitization & formatting, and TRG Launcher patch stack presence.

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "check.h"
#include "build_diagnostics.h"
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
  CHECK(crackdown::NormalizeLauncherLanguage("en") == "en");
  CHECK(crackdown::NormalizeLauncherLanguage("pt-BR") == "pt-BR");
  CHECK(crackdown::NormalizeLauncherLanguage("pt_BR") == "pt-BR");
  CHECK(crackdown::NormalizeLauncherLanguage("pt") == "pt-BR");
  CHECK(crackdown::NormalizeLauncherLanguage("unknown") == "en");

  crackdown::SetLauncherLanguage("en");
  CHECK(!crackdown::IsPortugueseBrazilActive());
  CHECK(std::string(crackdown::Tr("Play")) == "Play");
  CHECK(std::string(crackdown::Tr("Bug Report")) == "Bug Report");
  CHECK(std::string(crackdown::Tr("Sponsor on GitHub")) == "Sponsor on GitHub");

  crackdown::SetLauncherLanguage("pt-BR");
  CHECK(crackdown::IsPortugueseBrazilActive());
  CHECK(std::string(crackdown::Tr("Play")) == "Jogar");
  CHECK(std::string(crackdown::Tr("Save")) == "Salvar");
  CHECK(std::string(crackdown::Tr("Quit")) == "Sair");
  CHECK(std::string(crackdown::Tr("Bug Report")) == "Reportar Bug");
  CHECK(std::string(crackdown::Tr("Sponsor on GitHub")) == "Apoiar no GitHub");
  CHECK(std::string(crackdown::Tr("Open user folder")) == "Abrir pasta do usu\xC3\xA1rio");
  CHECK(std::string(crackdown::Tr("Untranslated sentinel string")) == "Untranslated sentinel string");

  crackdown::SetLauncherLanguage("en");
  CHECK(!crackdown::IsPortugueseBrazilActive());
}

void TestBugReportSanitizationAndDiscovery() {
  check::TempDir temp;
  const std::filesystem::path logs_dir = temp.path() / "logs";
  const std::filesystem::path fake_repo = temp.path() / "repo_root";
  std::filesystem::create_directories(logs_dir);

  const std::filesystem::path log1 = logs_dir / "session-001.log";
  check::WriteText(log1,
                   "Start from " + fake_repo.string() + "\\crackdown.exe\n"
                   "User profile C:\\Users\\Alice\\Documents\\save.bin\n"
                   "Linux home /home/alice/.config/crackdown\n"
                   "Error: test diagnostic line\n");

  const std::vector<crackdown::BugReportLogEntry> found = crackdown::DiscoverBugReportLogs(logs_dir);
  CHECK(found.size() == 1);
  CHECK(found[0].name == "session-001.log");

  const std::string sanitized = crackdown::ReadSanitizedLogTail(log1, {fake_repo});
  CHECK(sanitized.find(fake_repo.string()) == std::string::npos);
  CHECK(sanitized.find("<local-path>") != std::string::npos);
  CHECK(sanitized.find("Alice") == std::string::npos);
  CHECK(sanitized.find("alice") == std::string::npos);
  CHECK(sanitized.find("C:\\Users\\<user>") != std::string::npos);
  CHECK(sanitized.find("/home/<user>") != std::string::npos);
  CHECK(sanitized.find("Error: test diagnostic line") != std::string::npos);

  const crackdown::BugReportFacts facts{"0.6.2", "Release", "TU6", "Windows", "ReXGlue SDK 0.10.0"};
  const std::string md = crackdown::FormatBugReportMarkdown(facts, found[0].name, sanitized);
  CHECK(md.find("## Environment") != std::string::npos);
  CHECK(md.find("0.6.2 (Release)") != std::string::npos);
  CHECK(md.find("session-001.log") != std::string::npos);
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

int main() {
  TestPageIconsAtPhysicalDpiSizes();
  TestLocalizationEnAndPtBr();
  TestBugReportSanitizationAndDiscovery();
  TestBugReportDiagnosticBlockRetrieval();
  TestTrgPatchStack();
  return check::Finish("lote9_launcher_parity_tests");
}
