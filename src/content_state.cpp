#include "content_state.h"

#include <algorithm>
#include <format>

#include "save_generation.h"

namespace crackdown {

content::ContentState ContentSnapshot::State() const {
  content::ContentState state;
  state.title_update_installed = title_update.state == TitleUpdateState::kInstalled;
  state.title_update_usable = state.title_update_installed && title_update_build_available;
  state.free_for_all_installed = Installed(content::DlcPack::kFreeForAll);
  const DlcInfo* free_for_all = Find(content::DlcPack::kFreeForAll);
  state.free_for_all_carries_getting_busy =
      free_for_all && (free_for_all->capabilities & content::kGettingBusyCapability) != 0;
  state.save = saves.combined;
  state.save_switch_failed = save_switch_failed;
  return state;
}

const DlcInfo* ContentSnapshot::Find(content::DlcPack pack) const {
  const auto it = std::find_if(dlc.begin(), dlc.end(),
                               [&](const DlcInfo& info) { return info.verified && info.pack == pack; });
  return it == dlc.end() ? nullptr : &*it;
}

bool ContentSnapshot::Installed(content::DlcPack pack) const {
  return std::any_of(dlc.begin(), dlc.end(), [&](const DlcInfo& info) { return info.pack == pack; });
}

ContentSnapshot ReadContentSnapshot(const std::filesystem::path& user_data_root, bool title_update_build_available,
                                    const TitleUpdateDescriptor& update, const DlcLicensePolicy& policy) {
  ContentSnapshot snapshot;
  snapshot.title_update = CheckTitleUpdate(user_data_root, update);
  RepairDlcLicenseMasks(user_data_root, policy);
  snapshot.dlc = ListInstalledDlc(user_data_root);
  snapshot.title_update_build_available = title_update_build_available;
  snapshot.saves = CheckSaves(user_data_root);
  return snapshot;
}

const char* GuestBuildName(content::GuestBuild build) {
  return build == content::GuestBuild::kTitleUpdate6 ? "Title Update 6" : "base game";
}

std::vector<std::string> DescribeInstalledContent(const std::vector<DlcInfo>& installed, content::GuestBuild running,
                                                  bool getting_busy_setting) {
  std::vector<std::string> lines;
  const DlcInfo* free_for_all = nullptr;
  for (const DlcInfo& info : installed) {
    const char* name = info.pack == content::DlcPack::kUnknown ? "Unrecognized DLC" : content::DlcName(info.pack);
    lines.push_back(std::format("Content: {} {} {} license={} capabilities={}", name, info.content_id,
                                info.verified ? "verified" : "unverified", info.license_mask, info.capabilities));
    if (info.verified && info.pack == content::DlcPack::kFreeForAll) {
      free_for_all = &info;
    }
  }

  const char* off_because = nullptr;
  if (running != content::GuestBuild::kTitleUpdate6) {
    off_because = "the guest is not Title Update 6";
  } else if (!free_for_all) {
    off_because = "no verified Free-For-All Pack";
  } else if ((free_for_all->capabilities & content::kGettingBusyCapability) == 0) {
    off_because = "Free-For-All Capabilities.txt lacks it";
  } else if ((free_for_all->license_mask & content::kGettingBusyLicenseBit) == 0) {
    off_because = "Free-For-All license bit 0 is clear";
  }
  lines.push_back(std::format("Getting Busy: setting={} effective={}{}", getting_busy_setting ? "on" : "off",
                              off_because ? "off (" : "on", off_because ? std::string(off_because) + ")" : ""));
  return lines;
}

}  // namespace crackdown
