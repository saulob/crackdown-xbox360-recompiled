// The startup Splash scene's white backdrop: exactly that fill turns black, no other scene changes, and both builds
// patch the scene data where the XUI binary loader reads it.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.h"
#include "splash_backdrop.h"

using namespace crackdown;
namespace fs = std::filesystem;

namespace {

const fs::path kRepo = fs::path(CRACKDOWN_SRC_DIR) / "..";

std::vector<uint8_t> SplashLikeScene() {
  std::vector<uint8_t> xur(kSplashXurSize, 0x11);
  std::memcpy(xur.data(), "XUIB", 4);
  StoreBigEndian32(&xur[4], 5);
  StoreBigEndian32(&xur[8], 0);
  StoreBigEndian32(&xur[14], kSplashXurSize);
  std::memcpy(&xur[kSplashFigureOffset], kSplashFigure, sizeof(kSplashFigure));
  StoreBigEndian32(&xur[kSplashFillOffset], 0xFFFFFFFFu);
  return xur;
}

void TestOnlyTheFillChanges() {
  std::printf("the white backdrop fill becomes opaque black and nothing else in the scene moves\n");
  std::vector<uint8_t> xur = SplashLikeScene();
  const std::vector<uint8_t> original = xur;
  CHECK(BlackenSplashBackdrop(xur.data()));
  CHECK(LoadBigEndian32(&xur[kSplashFillOffset]) == 0xFF000000u);
  for (size_t i = 0; i < xur.size(); ++i) {
    CHECK((i > kSplashFillOffset && i < kSplashFillOffset + 4) || xur[i] == original[i]);
  }
  CHECK(!BlackenSplashBackdrop(xur.data()));
}

void TestOtherScenesAreLeftAlone() {
  std::printf("scenes that differ in format, size, figure or colour are not touched\n");
  for (const size_t at : {size_t(0), size_t(7), size_t(17), size_t(kSplashFigureOffset + 9), size_t(kSplashFillOffset)}) {
    std::vector<uint8_t> xur = SplashLikeScene();
    xur[at] ^= 0x01;
    const std::vector<uint8_t> original = xur;
    CHECK(!BlackenSplashBackdrop(xur.data()));
    CHECK(xur == original);
  }
}

void TestTheGameScene() {
  const fs::path package = kRepo / "game" / "assets" / "XUIFrontEnd" / "Scene.xzp";
  if (!fs::exists(package)) {
    std::printf("no game assets, the shipped scenes are not checked\n");
    return;
  }
  std::printf("among the shipped scenes only splash1.xur is changed\n");
  std::ifstream in(package, std::ios::binary);
  const std::vector<uint8_t> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  CHECK(data.size() > 22 && std::memcmp(data.data(), "XUIZ", 4) == 0);
  const uint32_t count = uint32_t(data[20]) << 8 | data[21];
  struct Entry {
    std::string name;
    uint32_t size, offset;
  };
  std::vector<Entry> entries;
  size_t at = 22;
  for (uint32_t i = 0; i < count; ++i) {
    Entry entry{{}, LoadBigEndian32(&data[at]), LoadBigEndian32(&data[at + 4])};
    const size_t length = data[at + 8];
    for (size_t c = 0; c < length; ++c) {
      entry.name += char(data[at + 9 + c * 2 + 1]);
    }
    at += 9 + length * 2;
    entries.push_back(entry);
  }
  std::vector<std::string> changed;
  for (const Entry& entry : entries) {
    if (!entry.name.ends_with(".xur")) {
      continue;
    }
    std::vector<uint8_t> xur(data.begin() + at + entry.offset, data.begin() + at + entry.offset + entry.size);
    xur.resize(std::max<size_t>(xur.size(), kSplashXurSize));
    if (BlackenSplashBackdrop(xur.data())) {
      changed.push_back(entry.name);
    }
  }
  CHECK(changed.size() == 1 && changed[0].ends_with("splash1.xur"));
}

void TestHookInBothBuilds() {
  std::printf("both builds patch at the loader's first read of the scene data (r29)\n");
  const std::string map = check::ReadText(kRepo / "config" / "tu6" / "address-map.csv");
  CHECK(map.find("site,crackdown_xur_splash_backdrop,826FC660,827859A8,815D0000,815D0000,,,") != std::string::npos);
  for (const char* path : {"config/overrides.toml", "config/tu6/overrides.toml"}) {
    std::string text = check::ReadText(kRepo / path);
    std::erase(text, '\r');
    CHECK(text.find("name = \"crackdown_xur_splash_backdrop\"\nregisters = [\"r29\"]\nafter_instruction = false") !=
          std::string::npos);
  }
  for (const char* dir : {"default", "tu6"}) {
    const fs::path generated = kRepo / "generated" / dir;
    if (!fs::exists(generated)) {
      std::printf("  %s: no generated code, skipped\n", dir);
      continue;
    }
    int calls = 0;
    for (const fs::directory_entry& entry : fs::directory_iterator(generated)) {
      if (entry.path().extension() == ".cpp") {
        const std::string text = check::ReadText(entry.path());
        const std::string call = "\tcrackdown_xur_splash_backdrop(ctx.r29);";
        for (size_t found = text.find(call); found != std::string::npos; found = text.find(call, found + 1)) {
          ++calls;
        }
      }
    }
    CHECK(calls == 1);
  }
}

}  // namespace

int main() {
  TestOnlyTheFillChanges();
  TestOtherScenesAreLeftAlone();
  TestTheGameScene();
  TestHookInBothBuilds();
  return check::Finish("splash_backdrop_tests");
}
