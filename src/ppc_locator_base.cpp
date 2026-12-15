#include "ppc_locator.h"

#include <utility>
#include <vector>

namespace crackdown::ppc {

std::vector<LocatorDescriptor> BaseLocatorInventory() {
  std::vector<LocatorDescriptor> inventory;
  auto add = [&inventory](const char* feature, const char* hook, const char* module, uint32_t address,
                          std::vector<uint32_t> pattern) {
    LocatorDescriptor site;
    site.feature = feature;
    site.hook = hook;
    site.build = "Base";
    site.module = module;
    site.guest_address = address;
    site.pattern = std::move(pattern);
    inventory.push_back(std::move(site));
  };
  const char* kExe = "default.xex";

  add("Skip intro", "EngineMovie", kExe, 0x826A8940u,
      {0x7D8802A6u, 0x484155D5u, 0x9421FF30u, 0x3D408209u, 0x3D6082BAu, 0x394A8280u, 0x547F103Au, 0x396B6E60u});
  add("Skip intro", "PlayVideo", kExe, 0x82624A30u,
      {0x7D8802A6u, 0x484994E9u, 0x9421FF90u, 0x7C7F1B78u, 0x7C9D2378u, 0x7CBE2B78u, 0x817F011Cu, 0x98DF004Cu});
  add("Frame timing", "FrameLoop", kExe, 0x826A7698u,
      {0x7D8802A6u, 0x4841687Du, 0x9421FF70u, 0x3D6082D0u, 0x894BF780u, 0x2B0A0000u, 0x419A000Cu, 0x39400000u});
  add("Frame timing", "SimulationUpdate", kExe, 0x826A6B50u,
      {0x7D8802A6u, 0x484173C9u, 0xDBE1FFD8u, 0x9421FF80u, 0x3FE082DEu, 0xFFE00890u, 0x39400000u, 0x817F25C0u});
  add("Frame delta", "FrameDelta", kExe, 0x8254C568u,
      {0x3D6082DEu, 0x816B25C0u, 0x896B000Du, 0x2B0B0000u, 0x419A0020u, 0x3D6082C6u, 0x396B3564u, 0xC00B0014u});
  add("Present interval", "PresentInterval", kExe, 0x826B1150u,
      {0x908333A4u, 0x4E800020u, 0x806333A4u, 0x4E800020u, 0x81632D34u, 0x508BB890u, 0x91632D34u, 0x4E800020u});
  add("GPU fence", "GpuFence", kExe, 0x826BB4F0u,
      {0x7D8802A6u, 0x48402A29u, 0x9421FF70u, 0x7C7F1B78u, 0x7C9E2378u, 0x7CBD2B78u, 0x815F2A10u, 0x817F2A1Cu});
  add("Mouse look", "AimUpdate", kExe, 0x824FD840u,
      {0x7D8802A6u, 0x485C06CDu, 0xDBC1FFB8u, 0xDBE1FFC0u, 0x9421FF20u, 0x7C7E1B78u, 0x3B400000u, 0x3B800000u});
  add("PC controls", "GameplayInput", kExe, 0x824F7B58u,
      {0x7D8802A6u, 0x485C63B1u, 0xDBE1FFB8u, 0x9421FF60u, 0x3D6082DEu, 0xFFE00890u, 0x7C7E1B78u, 0x816B3EA8u});
  add("Free aim", "TargetingInput", kExe, 0x824FF4A8u,
      {0x7D8802A6u, 0x485BEA69u, 0xDBE1FFC8u, 0x9421FF30u, 0x7C7C1B78u, 0x7CBE2B78u, 0x817C0124u, 0x2B0B0000u});
  add("Free aim", "TargetLock", kExe, 0x82578660u,
      {0x7D8802A6u, 0x485458B5u, 0x9421FF30u, 0x7C7F1B78u, 0x3BC00000u, 0x548B063Eu, 0x2B0B0000u, 0x9BDF07C2u});
  add("Free aim", "AimRay", kExe, 0x825765A8u,
      {0x7D8802A6u, 0x4854796Du, 0xDBE1FFD0u, 0x3980FFB0u, 0x13C161CFu, 0x3980FFC0u, 0x13E161CFu, 0x9421FEE0u});
  add("Free aim", "FindBestTarget", kExe, 0x82576860u,
      {0x7D8802A6u, 0x4854767Du, 0x3981FF68u, 0x48547CBDu, 0x3980FEF0u, 0x13E161CFu, 0x39809C80u, 0x4854BB89u});
  add("Free aim", "CameraAimFlag", kExe, 0x8228A828u,
      {0x7D8802A6u, 0x488336DDu, 0xDBC1FFA8u, 0xDBE1FFB0u, 0x9421FEE0u, 0x7C7F1B78u, 0x897F1904u, 0x2B0B0000u});
  add("Free aim", "CameraAimYaw", kExe, 0x82290398u,
      {0x7D8802A6u, 0x4882DB71u, 0x3981FFC0u, 0x4882E199u, 0x3980FF70u, 0x13E161CFu, 0x9421FE20u, 0x7C7F1B78u});
  add("Free aim", "CameraModeChange", kExe, 0x8228BAB8u,
      {0x7D8802A6u, 0x48832455u, 0xDBA1FFB0u, 0xDBC1FFB8u, 0xDBE1FFC0u, 0x3980FFA0u, 0x13E161CFu, 0x9421FF10u});
  add("Camera", "CameraUpdate", kExe, 0x82287130u,
      {0x7D8802A6u, 0x9181FFF8u, 0xFBC1FFE8u, 0xFBE1FFF0u, 0xDBC1FFD8u, 0xDBE1FFE0u, 0x9421FF10u, 0x7C7F1B78u,
       0x817F1964u, 0x2F0B0000u, 0x419A0254u, 0x3D6082DEu});
  add("Orb map", "OrbConstructed", kExe, 0x824EFD98u,
      {0x7D8802A6u, 0x9181FFF8u, 0xFBE1FFF0u, 0x9421FF90u, 0x7C7F1B78u, 0x4BEA8B45u, 0x3D608207u, 0x7FE3FB78u});
  add("Orb map", "OrbMapViewConstructed", kExe, 0x826400D8u,
      {0x7D8802A6u, 0x4847DE11u, 0x3981FF80u, 0x4847E441u, 0x9421FDB0u, 0x3D608207u, 0x7C7F1B78u, 0x3B6B047Cu});
  add("Character step", "WalkVelocity", kExe, 0x824FC190u,
      {0x7D8802A6u, 0x485C1D75u, 0x3981FFB8u, 0x485C23A9u, 0x9421FEC0u, 0x7C7A1B78u, 0x7CBB2B78u, 0x3B3A0118u});
  add("Jump height", "JumpLaunch", kExe, 0x822ECED0u,
      {0x7D8802A6u, 0x487D1041u, 0xDBA1FFB8u, 0xDBC1FFC0u, 0xDBE1FFC8u, 0x9421FF30u, 0x7C7F1B78u, 0x7C9C2378u});
  add("Infinite grenades", "crackdown_grenade_throw_decision", kExe, 0x82310538u,
      {0x2B0A0000u, 0x419A0020u, 0x817F0000u, 0x38800002u, 0x7FE3FB78u, 0x816B0424u, 0x7D6903A6u, 0x4E800421u});
  add("Vehicle action", "VehicleAction", kExe, 0x824A1708u,
      {0x7D8802A6u, 0x4861C811u, 0x9421FF70u, 0x7C7F1B78u, 0x3D608207u, 0x39010050u, 0x396B22DCu, 0x3D40830Au});
  add("Apply language", "ApplyLanguage", kExe, 0x823819A0u,
      {0x7D8802A6u, 0x9181FFF8u, 0xFBC1FFE8u, 0xFBE1FFF0u, 0x9421FF70u, 0x7C6B1B78u, 0x3FC082BBu, 0x38610050u});
  add("Main-menu quit", "MenuPopupOpen", kExe, 0x82678768u,
      {0x7D8802A6u, 0x9181FFF8u, 0x9421FFA0u, 0x48014BA5u, 0x39600000u, 0x91630004u, 0x4BCD8179u, 0x38E00000u});
  add("Frame timing", "TimingUpdate", kExe, 0x82324938u,
      {0x7D8802A6u, 0x487995DDu, 0x9421FF80u, 0x3D6082DEu, 0x814B25C0u, 0x896A000Du, 0x2B0B0000u, 0x419A001Cu});
  add("Orb map", "OrbListDescriptorShown", kExe, 0x823E9490u,
      {0x7D8802A6u, 0x486D4A75u, 0x9421FF40u, 0x3FE082DEu, 0x7C7A1B78u, 0x815F3F3Cu, 0x2B0A0000u, 0x409A0010u});
  add("System Link", "NetworkStart", kExe, 0x824613C8u,
      {0x7D8802A6u, 0x4865CB45u, 0x9421FF70u, 0x3D6082DEu, 0x908100ACu, 0x7CDD3378u, 0x3BC00001u, 0x57AA063Eu});
  add("System Link", "MultiplayerMenuBuilt", kExe, 0x82696898u,
      {0x7D8802A6u, 0x48427669u, 0x9421FF50u, 0x3B800000u, 0xF8A100D0u, 0x3D60820Eu, 0xF8C100D8u, 0x7C7B1B78u});
  add("System Link", "NetworkStop", kExe, 0x82460D60u,
      {0x7D8802A6u, 0x4865D1B1u, 0x9421FF00u, 0x3B800000u, 0x8964000Cu, 0x7C7B1B78u, 0x2B0B0000u, 0x3FA082DEu});
  return inventory;
}

}  // namespace crackdown::ppc
