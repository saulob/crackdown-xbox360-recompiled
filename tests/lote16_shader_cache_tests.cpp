#include "shader_cache_policy.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", msg);
  }
}

std::string ReadAllText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void TestConcurrencyLimitsAndResolution() {
#if defined(_WIN32)
  Check(std::string_view(crackdown::PipelineWorkerCvarName()) == "d3d12_pipeline_creation_threads",
        "Windows targets d3d12_pipeline_creation_threads");
#else
  Check(std::string_view(crackdown::PipelineWorkerCvarName()) == "vulkan_pipeline_creation_threads",
        "Linux targets vulkan_pipeline_creation_threads");
#endif

  Check(crackdown::RecommendedPipelineWorkerCount(1, 16384, false) == 1u,
        "single-core host uses 1 worker");
  Check(crackdown::RecommendedPipelineWorkerCount(8, 16384, true) == 4u,
        "Steam Deck / handheld 8-thread host caps workers at 4");
  Check(crackdown::RecommendedPipelineWorkerCount(16, 16384, false) == 4u,
        "16 GiB RAM host caps workers at 4");
  Check(crackdown::RecommendedPipelineWorkerCount(16, 8192, false) == 2u,
        "8 GiB RAM host caps workers at 2");
  Check(crackdown::RecommendedPipelineWorkerCount(32, 65536, false) == 8u,
        "high-core desktop caps workers at 8 instead of monopolizing all cores");

  // Auto default (-1 or empty) applies recommended cap; explicit user overrides are preserved.
  const auto auto_default = crackdown::ResolvePipelineWorkerSetting("-1", 32, 65536, false);
  Check(auto_default.has_value() && *auto_default == 8u,
        "auto default -1 resolves to capped worker count");
  const auto empty_default = crackdown::ResolvePipelineWorkerSetting("", 8, 16384, true);
  Check(empty_default.has_value() && *empty_default == 4u,
        "empty default resolves to handheld worker cap");
  Check(!crackdown::ResolvePipelineWorkerSetting("0", 32, 65536, false).has_value(),
        "explicit user override 0 (disabled) is preserved");
  Check(!crackdown::ResolvePipelineWorkerSetting("2", 32, 65536, false).has_value(),
        "explicit user override 2 is preserved");
  Check(!crackdown::ResolvePipelineWorkerSetting("12", 32, 65536, false).has_value(),
        "explicit user override 12 is preserved");
}

void TestShaderWaitFollowsFrameRate() {
  Check(crackdown::ShaderWaitMsFor(30) == 16, "30 FPS waits up to 16 ms a frame");
  Check(crackdown::ShaderWaitMsFor(60) == 8, "60 FPS waits up to 8 ms a frame");
  Check(crackdown::ShaderWaitMsFor(90) == 5, "90 FPS waits up to 5 ms a frame");
  for (int rate : {120, 144, 165, 240}) {
    Check(crackdown::ShaderWaitMsFor(rate) == 4, "high frame rates keep the 4 ms floor");
  }
  Check(crackdown::ShaderWaitMsFor(0) == 4, "unlimited waits 4 ms");
  Check(crackdown::ShaderWaitMsFor(-1) == 4, "an invalid rate is not a division by zero or a negative wait");

  const std::string app = ReadAllText(std::filesystem::path(CRACKDOWN_REPO_ROOT) / "src" / "crackdown_app.h");
  const auto apply = app.find("static void ApplyShaderWait()");
  Check(apply != std::string::npos, "CrackdownApp applies the shader wait");
  const std::string body = apply == std::string::npos ? std::string() : app.substr(apply, 400);
  Check(body.find("\"gpu.xenos.async_shader_wait_ms\"") != std::string::npos &&
            body.find("NormalizeFrameRate(crackdown::Settings().frame_rate.Get())") != std::string::npos,
        "the wait comes from the chosen frame rate");
  Check(body.find("rex::SettingLayer::kTitle") != std::string::npos,
        "the wait is a title default the settings file and command line can override");
  Check(app.find("frame_rate.Bind([](const rex::i32&) { ApplyShaderWait(); })") != std::string::npos,
        "a frame rate chosen in the launcher after start-up updates the wait");
  const auto worker_limit = app.find("void ApplyPipelineWorkerLimit()");
  Check(worker_limit != std::string::npos && app.find("ApplyShaderWait();", worker_limit) < apply,
        "the wait is applied again once the backend has registered its settings");
}

void TestPerformanceSummaryIsAutomatic() {
  const std::string app = ReadAllText(std::filesystem::path(CRACKDOWN_REPO_ROOT) / "src" / "crackdown_app.h");
  const auto apply = app.find("static void ApplyPerformanceSummary()");
  Check(apply != std::string::npos, "CrackdownApp enables the performance summary itself");
  const std::string body = apply == std::string::npos ? std::string() : app.substr(apply, 300);
  Check(body.find("\"gpu.xenos.performance_summary\", \"true\"") != std::string::npos &&
            body.find("rex::SettingLayer::kTitle") != std::string::npos,
        "the summary is a title default needing no settings.toml, environment or command line");
  const auto worker_limit = app.find("void ApplyPipelineWorkerLimit()");
  Check(worker_limit != std::string::npos && app.find("ApplyPerformanceSummary();", worker_limit) < apply,
        "it is applied once the backend has registered its settings");
  Check(ReadAllText(std::filesystem::path(CRACKDOWN_REPO_ROOT) / "src" / "settings.h").find("performance_summary") ==
            std::string::npos,
        "it is not a launcher or persisted setting");
}

void TestProductionIntegrationAndSdkCache() {
  const auto repo = std::filesystem::path(CRACKDOWN_REPO_ROOT);

  // Verify CrackdownApp applies the worker limit before SetupPresentation/PipelineCache::Initialize.
  const std::string app = ReadAllText(repo / "src" / "crackdown_app.h");
  const auto post_log = app.find("rex::Result<void> OnConfigure(");
  const auto worker_apply = app.find("ResolvePipelineWorkerSetting(");
  const auto set_flag = app.find("crackdown::SetSettingText(worker_setting");
  Check(post_log != std::string::npos && worker_apply != std::string::npos &&
            set_flag != std::string::npos && worker_apply > post_log && set_flag > worker_apply,
        "CrackdownApp configures the pipeline worker cap before the drivers start");

  // Verify patch 0114 preserves pending shader/pipeline storage flushes for D3D12 and Vulkan.
  const auto patch = repo / "patches" / "rexglue-sdk" / "0114-pipeline-storage-pending-flush.patch";
  Check(std::filesystem::exists(patch), "patch 0114-pipeline-storage-pending-flush.patch exists");
  const std::string patch_text = ReadAllText(patch);
  Check(patch_text.find("src/graphics/d3d12/pipeline_cache.cpp") != std::string::npos,
        "patch 0114 covers D3D12 pipeline_cache.cpp");
  Check(patch_text.find("src/graphics/vulkan/pipeline_cache.cpp") != std::string::npos,
        "patch 0114 covers Vulkan pipeline_cache.cpp");
  Check(patch_text.find("!flush_shaders && !flush_pipelines") != std::string::npos,
        "patch 0114 drains pending shader and pipeline flushes before waiting");

  // When the patched SDK source tree is present, verify ReXGlue owns cache header & version checks.
  const auto d3d12_cache = repo / "out" / "rexglue-sdk-src" / "src" / "graphics" / "d3d12" / "pipeline_cache.cpp";
  const auto vk_cache = repo / "out" / "rexglue-sdk-src" / "src" / "graphics" / "vulkan" / "pipeline_cache.cpp";
  if (std::filesystem::exists(d3d12_cache) && std::filesystem::exists(vk_cache)) {
    const std::string d3d_text = ReadAllText(d3d12_cache);
    const std::string vk_text = ReadAllText(vk_cache);
    Check(d3d_text.find("d3d12_pipeline_creation_threads") != std::string::npos &&
              d3d_text.find("DxbcShaderTranslator::Modification::kVersion") != std::string::npos &&
              d3d_text.find("PipelineDescription::kVersion") != std::string::npos,
          "ReXGlue D3D12 PipelineCache owns translator/pipeline versioning and worker cvar");
    Check(vk_text.find("vulkan_pipeline_creation_threads") != std::string::npos &&
              vk_text.find("SpirvShaderTranslator::Modification::kVersion") != std::string::npos &&
              vk_text.find("PipelineDescription::kVersion") != std::string::npos,
          "ReXGlue Vulkan PipelineCache owns translator/pipeline versioning and worker cvar");
  }
}

}  // namespace

int main() {
  TestConcurrencyLimitsAndResolution();
  TestShaderWaitFollowsFrameRate();
  TestPerformanceSummaryIsAutomatic();
  TestProductionIntegrationAndSdkCache();
  if (g_failures > 0) {
    std::printf("lote16_shader_cache_tests: FAILED (%d checks, %d failed)\n", g_checks, g_failures);
    return 1;
  }
  std::printf("lote16_shader_cache_tests: passed (%d checks)\n", g_checks);
  return 0;
}
