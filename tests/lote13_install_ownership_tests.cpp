// Lote 13: destination ownership and cross-game isolation. Verifies the Crackdown installer can
// never treat another game's directory as its own, while legacy Crackdown installs stay usable.
// All fixtures are isolated temporary directories outside the repository.

#include <filesystem>
#include <fstream>
#include <string>

#include "check.h"
#include "content_catalog.h"
#include "install_ownership.h"
#include "test_isolation.h"

namespace fs = std::filesystem;
using namespace crackdown;

namespace {

test_isolation::IsolatedTempDir MakeTemp(const std::string& tag) {
  return test_isolation::IsolatedTempDir::Create("crackdown_lote13_" + tag);
}

void WriteFile(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

void TestEmptyAndMissingAreReplaceable() {
  auto iso = MakeTemp("empty");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();

  OwnershipResult missing = ValidateDestinationOwnership(dir / "notyet", content::kTitleId);
  CHECK(missing.status == OwnershipStatus::kEmpty);
  CHECK(missing.can_replace());

  OwnershipResult empty = ValidateDestinationOwnership(dir, content::kTitleId);
  CHECK(empty.status == OwnershipStatus::kEmpty);
  CHECK(empty.can_replace());
  CHECK(iso.SafeCleanup());
}

void TestLegacyCrackdownInstallIsOwned() {
  auto iso = MakeTemp("legacy");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  WriteFile(dir / "default.xex", "legacy");

  const OwnershipResult result = ValidateDestinationOwnership(dir, content::kTitleId);
  CHECK(result.status == OwnershipStatus::kOwned);
  CHECK(result.can_replace());
  CHECK(iso.SafeCleanup());
}

void TestForeignMarkerIsRejected() {
  auto iso = MakeTemp("foreign");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  WriteFile(dir / ".dragons-crown-install", "foreign");

  const OwnershipResult result = ValidateDestinationOwnership(dir, content::kTitleId);
  CHECK(result.status == OwnershipStatus::kForeign);
  CHECK(!result.can_replace());
  CHECK(iso.SafeCleanup());
}

void TestAmbiguousNonEmptyIsRejected() {
  auto iso = MakeTemp("ambiguous");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  WriteFile(dir / "some-other-game.dat", "data");

  const OwnershipResult result = ValidateDestinationOwnership(dir, content::kTitleId);
  CHECK(result.status == OwnershipStatus::kAmbiguous);
  CHECK(!result.can_replace());
  CHECK(iso.SafeCleanup());
}

void TestMarkerWriteThenOwned() {
  auto iso = MakeTemp("marker");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  WriteFile(dir / "default.xex", "x");

  CHECK(WriteOwnershipMarker(dir, content::kTitleId));
  CHECK(fs::is_regular_file(dir / kOwnershipMarkerFile));

  const OwnershipResult result = ValidateDestinationOwnership(dir, content::kTitleId);
  CHECK(result.status == OwnershipStatus::kOwned);
  CHECK(result.can_replace());
  CHECK(iso.SafeCleanup());
}

void TestCrossGameScenario() {
  // Crackdown and Dragon in the same parent: each directory is validated independently.
  auto iso = MakeTemp("crossgame");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path parent = iso.path();
  const fs::path crackdown = parent / "crackdown";
  const fs::path dragon = parent / "dragons-crown";
  fs::create_directories(crackdown);
  fs::create_directories(dragon);
  WriteFile(crackdown / "default.xex", "crackdown");
  WriteFile(dragon / ".dragons-crown-install", "foreign");

  CHECK(ValidateDestinationOwnership(crackdown, content::kTitleId).status == OwnershipStatus::kOwned);
  CHECK(ValidateDestinationOwnership(dragon, content::kTitleId).status == OwnershipStatus::kForeign);
  CHECK(!ValidateDestinationOwnership(dragon, content::kTitleId).can_replace());
  CHECK(iso.SafeCleanup());
}

}  // namespace

int main() {
  TestEmptyAndMissingAreReplaceable();
  TestLegacyCrackdownInstallIsOwned();
  TestForeignMarkerIsRejected();
  TestAmbiguousNonEmptyIsRejected();
  TestMarkerWriteThenOwned();
  TestCrossGameScenario();
  return check::Finish("lote13_install_ownership_tests");
}