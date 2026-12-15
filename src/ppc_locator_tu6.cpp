#include "ppc_locator.h"

#include <utility>
#include <vector>

namespace crackdown::ppc {

std::vector<LocatorDescriptor> Tu6LocatorInventory() {
  std::vector<LocatorDescriptor> inventory;
  auto add = [&inventory](const char* feature, const char* hook, const char* module, uint32_t address,
                          std::vector<uint32_t> pattern) {
    LocatorDescriptor site;
    site.feature = feature;
    site.hook = hook;
    site.build = "Title Update 6";
    site.module = module;
    site.guest_address = address;
    site.pattern = std::move(pattern);
    inventory.push_back(std::move(site));
  };
  const char* kExp = "Default.xexp";

  add("Skip intro", "EngineMovie", kExp, 0x82730A70u,
      {0x7D8802A6u, 0x48416AC5u, 0x9421FF70u, 0x3D40820Au, 0x3D6082C3u, 0x394A4344u, 0x547F103Au, 0x396B7450u});
  add("Skip intro", "PlayVideo", kExp, 0x82696DA0u,
      {0x7D8802A6u, 0x484B0795u, 0x9421FF80u, 0x7C7F1B78u, 0x3B800000u, 0x7C9D2378u, 0x7CBE2B78u, 0x817F011Cu});
  add("Frame timing", "FrameLoop", kExp, 0x8272F7C0u,
      {0x7D8802A6u, 0x48417D75u, 0x9421FF70u, 0x3D6082D9u, 0x894B2CA8u, 0x2B0A0000u, 0x419A000Cu, 0x39400000u});
  add("Frame timing", "SimulationUpdate", kExp, 0x8272ED00u,
      {0x7D8802A6u, 0x48418839u, 0xDBE1FFD8u, 0x9421FF80u, 0x3FE082E8u, 0xFFE00890u, 0x39400000u, 0x817F9A14u});
  add("Frame delta", "FrameDelta", kExp, 0x825B7020u,
      {0x3D6082E8u, 0x816B9A14u, 0x896B000Du, 0x2B0B0000u, 0x419A0020u, 0x3D6082CFu, 0x396B6C84u, 0xC00B0014u});
  add("Present interval", "PresentInterval", kExp, 0x8273A4E8u,
      {0x908333A4u, 0x4E800020u, 0x806333A4u, 0x4E800020u, 0x81632D34u, 0x508BB890u, 0x91632D34u, 0x4E800020u});
  add("GPU fence", "GpuFence", kExp, 0x82744888u,
      {0x7D8802A6u, 0x48402CB1u, 0x9421FF70u, 0x7C7F1B78u, 0x7C9E2378u, 0x7CBD2B78u, 0x815F2A10u, 0x817F2A1Cu});
  add("Mouse look", "AimUpdate", kExp, 0x82560740u,
      {0x7D8802A6u, 0x485E6DEDu, 0xDBC1FFB8u, 0xDBE1FFC0u, 0x9421FF20u, 0x7C7E1B78u, 0x3B400000u, 0x3B800000u});
  add("PC controls", "GameplayInput", kExp, 0x825591D0u,
      {0x7D8802A6u, 0x485EE339u, 0xDBC1FF70u, 0xDBE1FF78u, 0x9421FF10u, 0x3D6082E8u, 0xFFE00890u, 0x7C7E1B78u});
  add("Free aim", "TargetingInput", kExp, 0x82562630u,
      {0x7D8802A6u, 0x485E4F01u, 0xDBE1FFC8u, 0x9421FF30u, 0x7C7C1B78u, 0x7CBE2B78u, 0x817C0124u, 0x2B0B0000u});
  add("Free aim", "TargetLock", kExp, 0x825E2FF8u,
      {0x7D8802A6u, 0x4856453Du, 0x9421FF30u, 0x7C7F1B78u, 0x3BC00000u, 0x548B063Eu, 0x2B0B0000u, 0x9BDF07CEu});
  add("Free aim", "AimRay", kExp, 0x825E0F40u,
      {0x7D8802A6u, 0x485665F5u, 0xDBE1FFD0u, 0x3980FFB0u, 0x13C161CFu, 0x3980FFC0u, 0x13E161CFu, 0x9421FEE0u});
  add("Free aim", "FindBestTarget", kExp, 0x825E11F8u,
      {0x7D8802A6u, 0x48566305u, 0x3981FF68u, 0x48566945u, 0x3980FEF0u, 0x13E161CFu, 0x39809C80u, 0x4856A811u});
  add("Free aim", "CameraAimFlag", kExp, 0x822B1AF0u,
      {0x7D8802A6u, 0x48895A35u, 0xDBC1FFA8u, 0xDBE1FFB0u, 0x9421FEE0u, 0x7C7F1B78u, 0x897F1924u, 0x2B0B0000u});
  add("Free aim", "CameraAimYaw", kExp, 0x822B82A0u,
      {0x7D8802A6u, 0x4888F289u, 0x3981FFC0u, 0x4888F8B1u, 0x3980FF70u, 0x13E161CFu, 0x9421FE20u, 0x7C7F1B78u});
  add("Free aim", "CameraModeChange", kExp, 0x822B2E18u,
      {0x7D8802A6u, 0x48894715u, 0x3981FFC8u, 0x48894D45u, 0x3980FF90u, 0x13E161CFu, 0x9421FF00u, 0x3D408200u});
  add("Camera", "CameraUpdate", kExp, 0x822AE1E0u,
      {0x7D8802A6u, 0x9181FFF8u, 0xFBC1FFE8u, 0xFBE1FFF0u, 0xDBC1FFD8u, 0xDBE1FFE0u, 0x9421FF10u, 0x7C7F1B78u,
       0x817F1984u, 0x2F0B0000u, 0x419A0258u, 0x3D6082E8u});
  add("Orb map", "OrbConstructed", kExp, 0x8254EF28u,
      {0x7D8802A6u, 0x9181FFF8u, 0xFBE1FFF0u, 0x9421FF90u, 0x7C7F1B78u, 0x4BE8A0E5u, 0x3D608207u, 0x7FE3FB78u});
  add("Orb map", "OrbMapViewConstructed", kExp, 0x826B3E98u,
      {0x7D8802A6u, 0x48493675u, 0x3981FF88u, 0x48493CA1u, 0x9421FDC0u, 0x3D608207u, 0x7C7F1B78u, 0x3B6B0594u});
  add("Character step", "WalkVelocity", kExp, 0x8255ED88u,
      {0x7D8802A6u, 0x485E8795u, 0x3981FFA8u, 0x485E8DCDu, 0x9421FEA0u, 0x7C791B78u, 0xFFA00890u, 0x7CB82B78u});
  add("Jump height", "crackdown_jump_launch_displacement", kExp, 0x8231EAA0u,
      {0x7D6903A6u, 0x4E800421u, 0x817F0010u, 0x806B00FCu, 0x81630000u, 0x816B0150u, 0x7D6903A6u, 0x4E800421u,
       0x7C6A1B78u, 0x39610060u, 0x813F0000u, 0x394A0030u});
  add("Infinite grenades", "crackdown_grenade_throw_decision", kExp, 0x8234353Cu,
      {0x2B0A0000u, 0x419A0020u, 0x817F0000u, 0x38800002u, 0x7FE3FB78u, 0x816B0428u, 0x7D6903A6u, 0x4E800421u});
  add("Vehicle action", "VehicleAction", kExp, 0x824F4600u,
      {0x7D8802A6u, 0x48652F39u, 0x9421FF70u, 0x7C7F1B78u, 0x3D608207u, 0x39010050u, 0x396B25DCu, 0x3D40830Cu});
  add("Apply language", "ApplyLanguage", kExp, 0x823C1188u,
      {0x7D8802A6u, 0x487863A1u, 0x9421FF10u, 0x3FA082C4u, 0x3F6082C4u, 0x3B800000u, 0x7F99E378u, 0x817DA458u});
  add("Main-menu quit", "MenuPopupOpen", kExp, 0x826F5250u,
      {0x7D8802A6u, 0x9181FFF8u, 0x9421FFA0u, 0x4801C2EDu, 0x39600000u, 0x91630004u, 0x4BB3EF69u, 0x38E00000u});
  add("Frame timing", "TimingUpdate", kExp, 0x82358AD0u,
      {0x7D8802A6u, 0x487EEA65u, 0x9421FF80u, 0x3D6082E8u, 0x814B9A14u, 0x896A000Du, 0x2B0B0000u, 0x419A001Cu});
  add("Orb map", "OrbListDescriptorShown", kExp, 0x824324E0u,
      {0x7D8802A6u, 0x48715045u, 0x9421FF40u, 0x3FE082E8u, 0x7C7A1B78u, 0x807FB3DCu, 0x2B030000u, 0x409A0010u});
  add("System Link", "NetworkStart", kExp, 0x824B38E8u,
      {0x7D8802A6u, 0x48693C45u, 0x9421FF70u, 0x3D6082E8u, 0x908100ACu, 0x7CDD3378u, 0x3BC00001u, 0x57AA063Eu});
  add("System Link", "MultiplayerMenuBuilt", kExp, 0x8271C328u,
      {0x7D8802A6u, 0x4842B1F9u, 0x9421FF50u, 0x3B800000u, 0xF8A100D0u, 0x3D60820Fu, 0xF8C100D8u, 0x7C7B1B78u});
  add("System Link", "NetworkStop", kExp, 0x824B3280u,
      {0x7D8802A6u, 0x486942B1u, 0x9421FF00u, 0x3B800000u, 0x8964000Cu, 0x7C7B1B78u, 0x2B0B0000u, 0x3FA082E8u});
  return inventory;
}

}  // namespace crackdown::ppc
