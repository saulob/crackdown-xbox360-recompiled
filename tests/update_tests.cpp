// Updater tests: semantic versions, release parsing, SHA-256, ZIP path safety, staging validation, jobs, rollback
// and the helper's logic. Nothing here starts, copies or replaces a program.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include "pe_imports.h"
#include "updater/helper_run.h"
#endif

#include "updater/github_release.h"
#include "updater/install_transaction.h"
#include "updater/sha256.h"
#include "updater/third_party/miniz/miniz.h"
#include "updater/update_job.h"
#include "updater/update_paths.h"
#include "updater/update_platform.h"
#include "updater/update_zip.h"
#include "updater/url_policy.h"
#include "updater/version.h"

using namespace trg::update;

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

class TempDir {
 public:
  TempDir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / ("crackdown-update-tests-" + std::to_string(now));
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  std::filesystem::path path;
};

void WriteFile(const std::filesystem::path& path, const std::string& content) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(content.data(), std::streamsize(content.size()));
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::string MakeZip(const std::vector<std::pair<std::string, std::string>>& entries) {
  mz_zip_archive archive{};
  if (mz_zip_writer_init_heap(&archive, 0, 0) == MZ_FALSE) {
    return {};
  }
  for (const auto& [name, content] : entries) {
    if (mz_zip_writer_add_mem(&archive, name.c_str(), content.data(), content.size(), MZ_BEST_COMPRESSION) ==
        MZ_FALSE) {
      mz_zip_writer_end(&archive);
      return {};
    }
  }
  void* data = nullptr;
  size_t size = 0;
  if (mz_zip_writer_finalize_heap_archive(&archive, &data, &size) == MZ_FALSE) {
    mz_zip_writer_end(&archive);
    return {};
  }
  std::string result(static_cast<const char*>(data), size);
  mz_free(data);
  mz_zip_writer_end(&archive);
  return result;
}

void TestVersions() {
  std::printf("semantic versions\n");
  const auto v040 = ParseVersion("v0.4.0");
  const auto v040_plain = ParseVersion("0.4.0");
  const auto v0410 = ParseVersion("0.4.10");
  const auto v049 = ParseVersion("0.4.9");
  const auto v050 = ParseVersion("0.5.0");
  const auto v100 = ParseVersion("1.0.0");
  CHECK(v040 && v040_plain && v0410 && v049 && v050 && v100);
  CHECK(*v040 == *v040_plain);
  CHECK(*v040 < *v049);
  CHECK(*v049 < *v0410);
  CHECK(*v040 < *v0410);
  CHECK(*v0410 < *v050);
  CHECK(*v050 < *v100);
  CHECK(v040->CoreString() == "0.4.0");
  CHECK(v100->ToString() == "1.0.0");

  const auto rc = ParseVersion("0.3.2-rc1");
  const auto rc2 = ParseVersion("0.3.2-rc.2");
  const auto rc10 = ParseVersion("0.3.2-rc.10");
  const auto stable = ParseVersion("0.3.2");
  CHECK(rc && rc2 && rc10 && stable);
  CHECK(*rc < *stable);
  CHECK(*rc2 < *rc10);
  const auto with_build = ParseVersion("0.3.2+abc");
  CHECK(with_build && with_build->build == "abc");
  CHECK(with_build && SemanticVersion::Compare(*with_build, *stable) == 0);
  CHECK(ParseVersion("0.3.2-rc1+build.5")->prerelease.size() == 1);

  CHECK(!ParseVersion("1.0"));
  CHECK(!ParseVersion("1.0.0.0"));
  CHECK(!ParseVersion("01.0.0"));
  CHECK(!ParseVersion("1.0.0-"));
  CHECK(!ParseVersion("v"));
  CHECK(ParseVersion("V0.4.1").has_value());
}

void TestReleases() {
  std::printf("release JSON\n");
  constexpr const char* kJson = R"({
    "tag_name": "v0.5.0",
    "draft": false,
    "prerelease": false,
    "html_url": "https://github.com/saulob/crackdown-xbox360-recompiled/releases/tag/v0.5.0",
    "assets": [
      {"name": "Crackdown-v0.5.0-windows-x64.zip",
       "browser_download_url": "https://github.com/example/release.zip",
       "size": 123456,
       "digest": "sha256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"},
      {"name": "Crackdown-v0.5.0-windows-x64.sha256",
       "browser_download_url": "https://github.com/example/release.zip.sha256",
       "size": 107,
       "digest": "sha256:BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB"}
    ]
  })";

  std::string error;
  const std::optional<Release> release = ParseRelease(kJson, &error);
  CHECK(release.has_value());
  CHECK(error.empty());
  if (!release) {
    return;
  }
  CHECK(release->tag == "v0.5.0");
  CHECK(release->version.CoreString() == "0.5.0");
  CHECK(IsInstallableRelease(*release));
  CHECK(release->html_url.rfind("https://", 0) == 0);
  CHECK(release->assets.size() == 2);
  const ReleaseAsset* asset = FindAsset(*release, "Crackdown-v0.5.0-windows-x64.zip");
  CHECK(asset != nullptr);
  CHECK(asset && asset->size == 123456);
  CHECK(asset && asset->sha256() == "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  CHECK(FindAsset(*release, "Crackdown-v0.5.1-windows-x64.zip") == nullptr);
  CHECK(FindAsset(*release, "CrackdownRecompiled-v0.5.0-x86_64.AppImage") == nullptr);

  const std::optional<Release> draft = ParseRelease(R"({
    "tag_name":"v0.5.1","draft":true,"prerelease":false,"assets":[]
  })");
  CHECK(draft && !IsInstallableRelease(*draft));
  const std::optional<Release> prerelease = ParseRelease(R"({
    "tag_name":"v0.5.1-rc1","draft":false,"prerelease":true,"assets":[]
  })");
  CHECK(prerelease && !IsInstallableRelease(*prerelease));
  const std::optional<Release> prerelease_tag = ParseRelease(R"({
    "tag_name":"v0.5.1-rc1","draft":false,"prerelease":false,"assets":[]
  })");
  CHECK(prerelease_tag && !IsInstallableRelease(*prerelease_tag));

  CHECK(!ParseRelease(R"({"tag_name": 42})").has_value());
  CHECK(!ParseRelease(R"({"tag_name": "not-a-version"})").has_value());
  CHECK(!ParseRelease("[]").has_value());
  CHECK(!ParseRelease("{").has_value());
  CHECK(!ParseRelease(R"({"tag_name":"v0.5.0","assets":{}})").has_value());
  CHECK(!ParseRelease(R"({"tag_name":"v0.5.0","assets":[{"name":"x"}]})").has_value());

  CHECK(ParseSha256Digest("sha256:abc") == std::nullopt);
  CHECK(ParseSha256Digest("md5:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == std::nullopt);
  CHECK(ParseSha256Digest("SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA") ==
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  CHECK(ParseSha256File("ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789  "
                        "Crackdown-v0.5.0-windows-x64.zip\n") ==
        "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  CHECK(ParseSha256File("not-a-hash  Crackdown-v0.5.0-windows-x64.zip") == std::nullopt);
}

void TestSha256() {
  std::printf("SHA-256\n");
  CHECK(Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  const std::string long_text(1000000, 'a');
  CHECK(Sha256Hex(long_text) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  CHECK(Sha256Hex("The quick brown fox jumps over the lazy dog") ==
        "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
  CHECK(Sha256Hex("tampered") != Sha256Hex("original"));

  TempDir temp;
  const std::filesystem::path file = temp.path / "hash.bin";
  WriteFile(file, "abc");
  std::string error;
  CHECK(Sha256FileHex(file, error) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(error.empty());
}

void TestZipAndStaging() {
  std::printf("ZIP extraction and staging\n");
  TempDir temp;
  std::string error;

  const std::filesystem::path wrapped_archive = temp.path / "wrapped.zip";
  const std::string wrapped = MakeZip({
      {"Crackdown-v0.5.0-windows-x64/crackdown.exe", "launcher"},
      {"Crackdown-v0.5.0-windows-x64/assets/launcher/header-art.png", "art"},
      {"Crackdown-v0.5.0-windows-x64/licenses/THIRD-PARTY-LICENSES.txt", "license"},
  });
  CHECK(!wrapped.empty());
  WriteFile(wrapped_archive, wrapped);
  const std::filesystem::path wrapped_staging = temp.path / "wrapped-staging";
  CHECK(ExtractZip(wrapped_archive, wrapped_staging, {}, error));
  std::filesystem::path wrapped_root;
  CHECK(ResolveStagingRoot(wrapped_staging, {"crackdown.exe"}, wrapped_root, error));
  CHECK(wrapped_root == wrapped_staging / "Crackdown-v0.5.0-windows-x64");
  CHECK(ReadFile(wrapped_root / "crackdown.exe") == "launcher");
  CHECK(ValidateStaging(wrapped_root, {"crackdown.exe", "assets/launcher/header-art.png"}, error));
  CHECK(ListStagingFiles(wrapped_root, error).size() == 3);

  const std::filesystem::path flat_archive = temp.path / "flat.zip";
  WriteFile(flat_archive, MakeZip({{"crackdown.exe", "launcher"},
                                   {"assets/launcher/header-art.png", "art"},
                                   {"licenses/THIRD-PARTY-LICENSES.txt", "license"}}));
  const std::filesystem::path flat_staging = temp.path / "flat-staging";
  CHECK(ExtractZip(flat_archive, flat_staging, {}, error));
  std::filesystem::path flat_root;
  CHECK(ResolveStagingRoot(flat_staging, {"crackdown.exe"}, flat_root, error));
  CHECK(flat_root == flat_staging);

  WriteFile(flat_root / "game" / "default.xex", "game");
  CHECK(!ValidateStaging(flat_root, {"crackdown.exe"}, error));
  std::filesystem::remove_all(flat_root / "game");

  WriteFile(flat_root / "user_data" / "settings.toml", "settings");
  CHECK(!ValidateStaging(flat_root, {"crackdown.exe"}, error));
  std::filesystem::remove_all(flat_root / "user_data");

  WriteFile(flat_root / "logs" / "a.log", "log");
  CHECK(!ValidateStaging(flat_root, {"crackdown.exe"}, error));
  std::filesystem::remove_all(flat_root / "logs");

  CHECK(!ValidateStaging(flat_root, {"missing.exe"}, error));

  const std::vector<std::string> unsafe_names = {
      "../evil",        "C:/evil",          "C:\\evil",     "\\\\server\\share", "a/../../b",
      "a\\..\\b",       "a//b",             "game/default.xex", "game\\default.xex", "user_data/settings.toml",
      "logs/a.log",     "cache/a.bin",      "dlc/a.bin",     "settings.toml",     "a/b.",
      "con",            "C:evil",           "4D5307DC/a",    "default.xex",
  };
  int rejected = 0;
  for (const std::string& name : unsafe_names) {
    const std::filesystem::path unsafe_archive = temp.path / "unsafe.zip";
    const std::string bytes = MakeZip({{name, "payload"}});
    CHECK(!bytes.empty());
    WriteFile(unsafe_archive, bytes);
    const std::filesystem::path unsafe_staging = temp.path / "unsafe-staging";
    std::filesystem::remove_all(unsafe_staging);
    if (!ExtractZip(unsafe_archive, unsafe_staging, {}, error)) {
      ++rejected;
    }
    CHECK(!std::filesystem::exists(temp.path / "evil"));
  }
  CHECK(rejected == int(unsafe_names.size()));
  CHECK(IsSymlinkZipEntry(0120000u << 16));
  CHECK(!IsSymlinkZipEntry(0100644u << 16));
  CHECK(!IsSymlinkZipEntry(0));

  const std::filesystem::path two_folders = temp.path / "two-folders.zip";
  WriteFile(two_folders, MakeZip({{"one/crackdown.exe", "one"}, {"two/crackdown.exe", "two"}}));
  const std::filesystem::path two_staging = temp.path / "two-staging";
  CHECK(ExtractZip(two_folders, two_staging, {}, error));
  std::filesystem::path two_root;
  CHECK(!ResolveStagingRoot(two_staging, {"crackdown.exe"}, two_root, error));

  const std::filesystem::path dot_archive = temp.path / "dot.zip";
  WriteFile(dot_archive, MakeZip({{"./crackdown.exe", "launcher"}}));
  const std::filesystem::path dot_staging = temp.path / "dot-staging";
  CHECK(ExtractZip(dot_archive, dot_staging, {}, error));
  CHECK(std::filesystem::exists(dot_staging / "crackdown.exe"));
}

std::filesystem::path MakeJob(UpdateJob& job, const std::filesystem::path& temp, const std::string& manifest_text) {
  const std::filesystem::path install = temp / "install dir";
  const std::filesystem::path staging = temp / "staging dir";
  const std::filesystem::path backup = temp / "backup dir";
  const std::filesystem::path manifest = temp / "manifest.txt";
  std::filesystem::create_directories(install);
  std::filesystem::create_directories(staging);
  WriteFile(manifest, manifest_text);
  job = {};
  job.parent_pid = 1234;
  job.install_dir = install;
  job.staging_dir = staging;
  job.backup_dir = backup;
  job.manifest_file = manifest;
  job.restart_executable = install / "crackdown.exe";
  job.log_file = temp / "trg-updater.log";
  return install;
}

void TestJobs() {
  std::printf("update jobs\n");
  TempDir temp;
  UpdateJob job;
  const std::filesystem::path install = MakeJob(job, temp.path, "crackdown.exe\n");
  WriteFile(install / "crackdown.exe", "old launcher");
  WriteFile(job.staging_dir / "crackdown.exe", "launcher");
  job.restart_arguments = {"--user_data_root=with space", "--crackdown_launcher=true", ""};

  std::string error;
  const std::filesystem::path job_file = temp.path / "job.txt";
  CHECK(WriteUpdateJob(job_file, job, error));
  const std::optional<UpdateJob> read = ReadUpdateJob(job_file, error);
  CHECK(read.has_value());
  if (read) {
    CHECK(read->parent_pid == 1234);
    CHECK(read->install_dir == install);
    CHECK(read->restart_arguments == job.restart_arguments);
  }

  CHECK(ValidateInstallJob(job, error));

  UpdateJob inside = job;
  inside.staging_dir = install / "staging";
  std::filesystem::create_directories(inside.staging_dir);
  CHECK(!ValidateInstallJob(inside, error));

  UpdateJob relative = job;
  relative.manifest_file = "manifest.txt";
  CHECK(!ValidateInstallJob(relative, error));

  UpdateJob outside = job;
  outside.restart_executable = temp.path / "elsewhere.exe";
  CHECK(!ValidateInstallJob(outside, error));

  UpdateJob no_manifest = job;
  no_manifest.manifest_file = temp.path / "missing.txt";
  CHECK(!ValidateInstallJob(no_manifest, error));
}

void TestManifest() {
  std::printf("manifest validation\n");
  TempDir temp;
  UpdateJob job;
  const std::filesystem::path install = MakeJob(job, temp.path, "../evil\n");
  WriteFile(install / "crackdown.exe", "old launcher");
  WriteFile(job.staging_dir / "crackdown.exe", "new launcher");
  std::string error;
  InstallOutcome outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kInvalidJob);
  CHECK(ReadFile(install / "crackdown.exe") == "old launcher");

  WriteFile(job.manifest_file, "game/default.xex\n");
  WriteFile(job.staging_dir / "game" / "default.xex", "replacement");
  outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kInvalidJob);
  CHECK(ReadFile(install / "crackdown.exe") == "old launcher");

  WriteFile(job.manifest_file, "missing.dll\n");
  outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kInvalidJob);

  WriteFile(job.manifest_file, "");
  outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kInvalidJob);

  WriteFile(job.manifest_file, "crackdown.exe\nrexruntime.dll\ncrackdown.exe\n");
  WriteFile(job.staging_dir / "rexruntime.dll", "new runtime");
  outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kSuccess);
  CHECK(ReadFile(install / "crackdown.exe") == "new launcher");
  CHECK(ReadFile(install / "rexruntime.dll") == "new runtime");
}

void TestSameVersionReplacement() {
  std::printf("same-version replacement\n");
  TempDir temp;
  UpdateJob job;
  const std::filesystem::path install = MakeJob(job, temp.path, "crackdown.exe\nrelease-version.txt\n");
  job.restart_executable = install / "crackdown.exe";
  WriteFile(install / "crackdown.exe", "DEVELOPMENT_BUILD");
  WriteFile(install / "release-version.txt", "0.4.0");
  WriteFile(install / "user_data" / "settings.toml", "player settings");
  WriteFile(install / "notes.txt", "keep me");
  WriteFile(job.staging_dir / "crackdown.exe", "PUBLIC_RELEASE");
  WriteFile(job.staging_dir / "release-version.txt", "0.4.0");

  const InstallOutcome outcome = InstallFiles(job, {}, false);
  CHECK(outcome.status == InstallStatus::kSuccess);
  CHECK(ReadFile(install / "crackdown.exe") == "PUBLIC_RELEASE");
  CHECK(ReadFile(install / "release-version.txt") == "0.4.0");
  CHECK(ReadFile(install / "user_data" / "settings.toml") == "player settings");
  CHECK(ReadFile(install / "notes.txt") == "keep me");
}

void TestRollback() {
  std::printf("install and rollback\n");
  TempDir temp;
  UpdateJob job;
  const std::filesystem::path install = MakeJob(job, temp.path, "");
  const std::filesystem::path staging = job.staging_dir;
  const std::filesystem::path manifest = job.manifest_file;
  WriteFile(install / "crackdown.exe", "old launcher");
  WriteFile(install / "rexruntime.dll", "old runtime");
  WriteFile(install / "user_data" / "settings.toml", "player settings");
  WriteFile(install / "user_data" / "4D5307DC" / "profile.bin", "profile data");
  WriteFile(install / "game" / "default.xex", "game files");
  WriteFile(install / "game" / "dlc" / "Four-Play Pack" / "content.bin", "dlc");
  WriteFile(install / "logs" / "session.log", "log");
  WriteFile(install / "cache" / "4D5307DC" / "pipeline.bin", "shader cache");
  WriteFile(install / "custom-notes.txt", "keep me");

  auto stage = [&] {
    WriteFile(staging / "crackdown.exe", "new launcher");
    WriteFile(staging / "trg-updater.exe", "new helper");
    WriteFile(staging / "rexruntime.dll", "new runtime");
    WriteFile(staging / "assets" / "new" / "data.png", "new nested file");
    WriteFile(manifest, "crackdown.exe\ntrg-updater.exe\nrexruntime.dll\nassets/new/data.png\n");
  };
  stage();

  int replacements = 0;
  InstallOptions fail;
  fail.replace = [&replacements](const std::filesystem::path& from, const std::filesystem::path& to) {
    ++replacements;
    if (replacements == 3) {
      return false;
    }
    std::error_code ec;
    std::filesystem::rename(from, to, ec);
    return !ec;
  };
  InstallOutcome failed = InstallFiles(job, fail, false);
  CHECK(failed.status == InstallStatus::kInstallFailedRolledBack);
  CHECK(ReadFile(install / "crackdown.exe") == "old launcher");
  CHECK(!std::filesystem::exists(install / "trg-updater.exe"));
  CHECK(ReadFile(install / "rexruntime.dll") == "old runtime");
  CHECK(ReadFile(install / "user_data" / "settings.toml") == "player settings");
  CHECK(ReadFile(install / "user_data" / "4D5307DC" / "profile.bin") == "profile data");
  CHECK(ReadFile(install / "game" / "default.xex") == "game files");
  CHECK(ReadFile(install / "game" / "dlc" / "Four-Play Pack" / "content.bin") == "dlc");
  CHECK(ReadFile(install / "logs" / "session.log") == "log");
  CHECK(ReadFile(install / "cache" / "4D5307DC" / "pipeline.bin") == "shader cache");
  CHECK(ReadFile(install / "custom-notes.txt") == "keep me");

  stage();
  replacements = 0;
  const InstallOutcome success = InstallFiles(job, {}, false);
  CHECK(success.status == InstallStatus::kSuccess);
  CHECK(ReadFile(install / "crackdown.exe") == "new launcher");
  CHECK(ReadFile(install / "trg-updater.exe") == "new helper");
  CHECK(ReadFile(install / "rexruntime.dll") == "new runtime");
  CHECK(ReadFile(install / "assets" / "new" / "data.png") == "new nested file");
  CHECK(ReadFile(install / "user_data" / "settings.toml") == "player settings");
  CHECK(ReadFile(install / "user_data" / "4D5307DC" / "profile.bin") == "profile data");
  CHECK(ReadFile(install / "game" / "default.xex") == "game files");
  CHECK(ReadFile(install / "game" / "dlc" / "Four-Play Pack" / "content.bin") == "dlc");
  CHECK(ReadFile(install / "logs" / "session.log") == "log");
  CHECK(ReadFile(install / "cache" / "4D5307DC" / "pipeline.bin") == "shader cache");
  CHECK(ReadFile(install / "custom-notes.txt") == "keep me");
}

void TestPackagingNames() {
  std::printf("packaging names\n");
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_SRC_DIR).parent_path();
  const std::string config = ReadFile(std::filesystem::path(CRACKDOWN_SRC_DIR) / "update_config.cpp");
  const std::string cmake = ReadFile(root / "CMakeLists.txt");
  const std::string windows_package = ReadFile(root / "tools" / "package-release.ps1");
  const std::string linux_package = ReadFile(root / "tools" / "package-linux.sh");
  const std::string launcher = ReadFile(std::filesystem::path(CRACKDOWN_SRC_DIR) / "launcher.cpp");

  CHECK(config.find("https://api.github.com/repos/saulob/crackdown-xbox360-recompiled/releases/latest") !=
        std::string::npos);
  CHECK(config.find("Crackdown-v\" + version.CoreString() + \"-windows-x64.zip") != std::string::npos);
  CHECK(config.find("Crackdown-v\" + version.CoreString() + \"-windows-x64.sha256") != std::string::npos);
  CHECK(config.find("CrackdownRecompiled-v\" + version.CoreString() + \"-x86_64.AppImage") != std::string::npos);
  CHECK(config.find("CrackdownRecompiled-v\" + version.CoreString() + \"-x86_64.sha256") != std::string::npos);
  CHECK(config.find("config.current_version = CRACKDOWN_PORT_VERSION;") != std::string::npos);
  CHECK(config.find("--crackdown_skip_launcher") != std::string::npos);
  CHECK(config.find("--crackdown_launcher=true") != std::string::npos);
  CHECK(config.find("Environment(\"CD_UPDATE_TEST\")") != std::string::npos);
  CHECK(config.find("#if defined(CRACKDOWN_UPDATE_TEST_OVERRIDES)") <
        config.find("Environment(\"CD_UPDATE_TEST\")"));
  CHECK(config.find("config.download_url_prefix = kDownloadUrlPrefix;") != std::string::npos);
  CHECK(config.find("\"https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/\"") !=
        std::string::npos);
  CHECK(cmake.find("$<$<NOT:$<CONFIG:Release>>:CRACKDOWN_UPDATE_TEST_OVERRIDES>") != std::string::npos);
  CHECK(config.find("*value == \"1\"") != std::string::npos);

  CHECK(cmake.find("project(crackdown VERSION") != std::string::npos);
  CHECK(cmake.find("trg-updater") != std::string::npos);
  CHECK(cmake.find("update_config.cpp") != std::string::npos);
  CHECK(windows_package.find("Crackdown-v$Version-windows-x64") != std::string::npos);
  CHECK(windows_package.find("trg-updater.exe") != std::string::npos);
  CHECK(windows_package.find("project\\(\\s*crackdown\\s+VERSION") != std::string::npos);
  CHECK(linux_package.find("CrackdownRecompiled-v$VERSION-x86_64") != std::string::npos);
  CHECK(linux_package.find("project\\([[:space:]]*crackdown[[:space:]]+VERSION") != std::string::npos);

  CHECK(launcher.find("\"v\" CRACKDOWN_PORT_VERSION") != std::string::npos);
  CHECK(launcher.find("ui.Info(\"Port version\", CRACKDOWN_PORT_VERSION)") != std::string::npos);
}

void TestUrlPolicy() {
  std::printf("url policy\n");
  const std::vector<std::string> hosts = GitHubReleaseHosts();
  const std::string prefix = "https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/";
  CHECK(UrlHostAllowed("https://api.github.com/repos/saulob/crackdown-xbox360-recompiled/releases/latest", hosts));
  CHECK(UrlHostAllowed("https://release-assets.githubusercontent.com/github-production-release-asset/1?sig=a", hosts));
  CHECK(UrlHostAllowed("https://objects.githubusercontent.com/x", hosts));
  CHECK(UrlHostAllowed("HTTPS://GitHub.com:443/saulob", hosts));
  CHECK(!UrlHostAllowed("http://github.com/saulob", hosts));
  CHECK(!UrlHostAllowed("https://example.com/github.com", hosts));
  CHECK(!UrlHostAllowed("https://github.com.example.com/x", hosts));
  CHECK(!UrlHostAllowed("https://github.com@example.com/x", hosts));
  CHECK(!UrlHostAllowed("https://github.com:8443/x", hosts));
  CHECK(!UrlHostAllowed("https://github.com\\@example.com/x", hosts));
  CHECK(!UrlHostAllowed("https://", hosts));
  CHECK(!UrlHostAllowed("https://github.com/x", {}));

  CHECK(UrlAllowed(prefix + "v0.5.0/Crackdown-v0.5.0-windows-x64.zip", hosts, prefix));
  CHECK(!UrlAllowed("https://github.com/someone/else/releases/download/v1/Crackdown-v1-windows-x64.zip", hosts,
                    prefix));
  CHECK(!UrlAllowed("https://objects.githubusercontent.com/Crackdown-v0.5.0-windows-x64.zip", hosts, prefix));

  // Every redirect hop goes back through the policy instead of being followed by WinHTTP or curl.
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_SRC_DIR).parent_path();
  const std::string patch = ReadFile(root / "patches" / "trg-launcher" / "0003-download-allowed-urls.patch");
  CHECK(patch.find("+  std::function<bool(const std::string& url)> allow_url;") != std::string::npos);
  CHECK(patch.find("WINHTTP_OPTION_REDIRECT_POLICY_NEVER") != std::string::npos);
  CHECK(patch.find("--max-redirs 0") != std::string::npos);
  CHECK(patch.find("if (!options.allow_url(current)) {") != std::string::npos);
  const std::string controller =
      ReadFile(std::filesystem::path(CRACKDOWN_SRC_DIR) / "updater" / "update_controller.cpp");
  CHECK(controller.find("options.allow_url = ") != std::string::npos);
  CHECK(controller.find("IsHttpsUrl") == std::string::npos);
}

void TestPaths() {
  std::printf("path safety\n");
  CHECK(IsSafeRelativePath("crackdown.exe"));
  CHECK(IsSafeRelativePath("trg-updater.exe"));
  CHECK(IsSafeRelativePath("assets/launcher/header-art.png"));
  CHECK(IsSafeRelativePath("./crackdown.exe"));
  CHECK(IsSafeRelativePath("Crackdown-v0.5.0-windows-x64/crackdown.exe"));
  CHECK(!IsSafeRelativePath("../crackdown.exe"));
  CHECK(!IsSafeRelativePath("/absolute"));
  CHECK(!IsSafeRelativePath("C:/crackdown.exe"));
  CHECK(!IsSafeRelativePath("\\\\server\\share"));
  CHECK(!IsSafeRelativePath("a//b"));
  CHECK(!IsSafeRelativePath("a/./../b"));
  CHECK(IsProtectedRelativePath("game/default.xex"));
  CHECK(IsProtectedRelativePath("game/dlc/Four-Play Pack/content.bin"));
  CHECK(IsProtectedRelativePath("dlc/Free-For-All Pack/content.bin"));
  CHECK(IsProtectedRelativePath("Four-Play Pack/content.bin"));
  CHECK(IsProtectedRelativePath("Free-For-All Pack/content.bin"));
  CHECK(IsProtectedRelativePath("game-install-temp/default.xex"));
  CHECK(IsProtectedRelativePath("game-install-backup/default.xex"));
  CHECK(IsProtectedRelativePath("user_data/settings.toml"));
  CHECK(IsProtectedRelativePath("user_data/4D5307DC/profile.bin"));
  CHECK(IsProtectedRelativePath("logs/a.log"));
  CHECK(IsProtectedRelativePath("cache/4D5307DC/a.bin"));
  CHECK(IsProtectedRelativePath("content/foo"));
  CHECK(IsProtectedRelativePath("screenshots/a.png"));
  CHECK(IsProtectedRelativePath("settings.toml"));
  CHECK(IsProtectedRelativePath("settings.toml.bak"));
  CHECK(IsProtectedRelativePath("settings.toml.invalid"));
  CHECK(IsProtectedRelativePath("4D5307DC/profile.bin"));
  CHECK(IsProtectedRelativePath("default.xex"));
  CHECK(IsProtectedRelativePath("DVD.iso"));
  CHECK(IsProtectedRelativePath("game/DVD.dvd"));
  CHECK(IsProtectedRelativePath("save/a.sav"));
  CHECK(!IsProtectedRelativePath("crackdown.exe"));
  CHECK(!IsProtectedRelativePath("trg-updater.exe"));
  CHECK(!IsProtectedRelativePath("rexruntime.dll"));
  CHECK(!IsProtectedRelativePath("rexgpu-xenos.dll"));
  CHECK(!IsProtectedRelativePath("crackdown.toml"));
  CHECK(!IsProtectedRelativePath("assets/launcher/header-art.png"));
  CHECK(!IsProtectedRelativePath("glyphs/button_glyphs.dds"));
  CHECK(!IsProtectedRelativePath("licenses/THIRD-PARTY-LICENSES.txt"));
  CHECK(!IsProtectedRelativePath("README.txt"));
  CHECK(!IsProtectedRelativePath("LICENSE"));
}

constexpr unsigned long kNoSuchProcess = 0x7FFFFFF0;

void TestWaitForProcess() {
  std::printf("parent wait\n");
  std::string error;
  CHECK(WaitForProcess(kNoSuchProcess, 1000, error));
  CHECK(!WaitForProcess(CurrentProcessId(), 1, error));
  CHECK(error == "The launcher did not exit in time.");
}

#if defined(_WIN32)

std::string Narrow(const wchar_t* text) {
  const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  std::string result(size_t(std::max(length, 1)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
  result.resize(result.size() - 1);
  return result;
}

void TestRestartCommandLine() {
  std::printf("restart command line\n");
  const std::vector<std::string> arguments = {"plain",        "--user_data_root=with space", "",
                                              "quote\"inside", "trailing\\",                  "C:\\with space\\",
                                              "tab\there",    "caf\xC3\xA9"};
  const std::filesystem::path program = "C:\\Program Folder\\crackdown.exe";
  int count = 0;
  wchar_t** parsed = CommandLineToArgvW(BuildCommandLine(program, arguments).c_str(), &count);
  CHECK(parsed != nullptr);
  CHECK(count == int(arguments.size()) + 1);
  if (parsed && count == int(arguments.size()) + 1) {
    CHECK(std::filesystem::path(parsed[0]) == program);
    for (size_t i = 0; i < arguments.size(); ++i) {
      CHECK(Narrow(parsed[i + 1]) == arguments[i]);
    }
  }
  LocalFree(parsed);
}

void TestUpdateEnvironment() {
  std::printf("restart environment\n");
  const wchar_t block[] =
      L"=C:=C:\\\0A=1\0CD_UPDATE_TEST=1\0cd_update_test_release_json=x\0CD_UPDATE_TEST_CURRENT_VERSION=1\0"
      L"CD_UPDATE_TEST_ASSET_SHA256=1\0CD_UPDATE_TEST_OTHER=2\0B=\0";
  const wchar_t kept[] = L"=C:=C:\\\0A=1\0CD_UPDATE_TEST_OTHER=2\0B=\0";
  CHECK(FilterUpdateTestEnvironment(block) == std::vector<wchar_t>(std::begin(kept), std::end(kept)));
}

void TestHelperRefusals() {
  std::printf("helper refusals\n");
  TempDir temp;
  CHECK(RunUpdateHelper(temp.path / "missing job.txt") == 2);
  std::string log = ReadFile(temp.path / "trg-updater.log");
  CHECK(log.find("job read failed") != std::string::npos);
  CHECK(log.find("exit code: 2") != std::string::npos);

  // The launcher named to be restarted does not exist, so nothing is started.
  UpdateJob job;
  const std::filesystem::path install = MakeJob(job, temp.path, "../evil\n");
  job.parent_pid = kNoSuchProcess;
  const std::filesystem::path job_file = temp.path / "job.txt";
  std::string error;
  CHECK(WriteUpdateJob(job_file, job, error));
  CHECK(RunUpdateHelper(job_file) == 4);
  log = ReadFile(job.log_file);
  CHECK(log.find("parent exited") != std::string::npos);
  CHECK(log.find("install result: ") != std::string::npos);
  CHECK(log.find("could not restart the previous launcher") != std::string::npos);
  CHECK(std::filesystem::exists(job_file));
  CHECK(std::filesystem::is_empty(install));
}

void TestHelperImports(const std::filesystem::path& helper) {
  std::printf("helper imports\n");
  const std::vector<std::string> imports = pe_imports::ImportedLibraries(helper);
  CHECK(!imports.empty());
  for (const std::string& library : imports) {
    if (!pe_imports::IsSystemLibrary(library)) {
      std::printf("  helper imports %s\n", library.c_str());
    }
    CHECK(pe_imports::IsSystemLibrary(library));
  }
}

#else

void TestUpdateEnvironment() {
  std::printf("restart environment\n");
  const char* const entries[] = {"A=1", "CD_UPDATE_TEST=1", "CD_UPDATE_TEST_RELEASE_JSON=x",
                                 "CD_UPDATE_TEST_CURRENT_VERSION=1", "CD_UPDATE_TEST_ASSET_SHA256=1",
                                 "CD_UPDATE_TEST_OTHER=2", "B=", nullptr};
  CHECK((FilterUpdateTestEnvironment(entries) == std::vector<std::string>{"A=1", "CD_UPDATE_TEST_OTHER=2", "B="}));
}

#endif

}  // namespace

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  TestVersions();
  TestReleases();
  TestSha256();
  TestZipAndStaging();
  TestJobs();
  TestManifest();
  TestSameVersionReplacement();
  TestRollback();
  TestPackagingNames();
  TestUrlPolicy();
  TestPaths();
  TestWaitForProcess();
  TestUpdateEnvironment();
#if defined(_WIN32)
  TestRestartCommandLine();
  TestHelperRefusals();
  TestHelperImports(argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path(CRACKDOWN_UPDATER_EXE));
#endif
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
