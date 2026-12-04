#pragma once

#include <cstdint>

// SHA-1 and size of every file in the original packages, from an independent STFS extractor.
namespace dlc_real_hashes {

struct File {
  const char* path;
  uint64_t size;
  const char* sha1;
};

inline constexpr File kFourPlay[] = {
    {"Agents.txt", 228, "cf14247292c5754521a5254d77cdd62d29524a0f"},
    {"Capabilities.txt", 3, "f0aedf295071ed34ab8c6a7692223d22b6a19841"},
    {"Digest.txt", 582, "137461670e18a96a1e17cc65a3f4a8f40eb4a1d4"},
    {"FullCity_DLCAgents.dff", 10396, "a39deb8657c1bbc2dfff858a7007a601d63b0cb6"},
    {"Streaming/FullCity_DLCAgents.resblock", 8585216, "c60b17ffd1137c22832193ca7589eb6b4b379b83"},
    {"XUIFrontEnd/Scene.xzp", 369019, "edb649056198cd99afb764c443b734a5c7f9e815"},
};

inline constexpr File kFreeForAll[] = {
    {"Agents.txt", 228, "cf14247292c5754521a5254d77cdd62d29524a0f"},
    {"Audio/VoiceSounds.apk", 22317056, "d7f1e653c6714f80d81efb359cddcd54fb17ea4a"},
    {"Audio/generic.xwb", 9132032, "3851ac1312db18b82409e27ea59e10a3a3921e08"},
    {"Audio/materials.xwb", 5427200, "c2f8852248de45ba63adad05888b3d9ff4c2fd79"},
    {"Audio/sounddetails.dat", 299508, "f0645bd0002416afea08ba27f516a3f8cb655267"},
    {"Capabilities.txt", 3, "e925cc2bdc642a0866a7dd5a95f1f9d220b5856e"},
    {"Digest2.txt", 2778, "19c11531d7766564a6ef1f96fd1a3fcb54e0f0c0"},
    {"FullCity_DLCAgents.dff", 10398, "9607dc092372ad1a95d93dece6fd4124dffc6ad0"},
    {"Local/cs-CZ/XUIFrontEnd/Scene_CommonDLC.xzp", 257044, "7ee59e87a2f6361bcb7d179b90b9b6b1785edfc7"},
    {"Local/de-DE/XUIFrontEnd/Scene_CommonDLC.xzp", 257151, "671fa10cad19c637ad0821ca273aad122a05f3b2"},
    {"Local/en-US/XUIFrontEnd/Scene_CommonDLC.xzp", 165742, "5f2d169d137a4ef591f0c3a60ed97a840f5cd27a"},
    {"Local/es-ES/XUIFrontEnd/Scene_CommonDLC.xzp", 257893, "30827499e8831c076baddaa87d451b360dfe0efb"},
    {"Local/es-LA/XUIFrontEnd/Scene_CommonDLC.xzp", 257897, "017ccd06d095f2ae2493add1fe1c4bcf1e5f662c"},
    {"Local/fr-FR/XUIFrontEnd/Scene_CommonDLC.xzp", 257440, "c25141a20c1feb8948bcfbcd7576fddf599fba1c"},
    {"Local/hu-HU/XUIFrontEnd/Scene_CommonDLC.xzp", 257326, "33b0176ff8db5da7dacbf2ce3095033c898139d8"},
    {"Local/it-IT/XUIFrontEnd/Scene_CommonDLC.xzp", 257651, "76b9b8cb7b1b799783e036ae8bf5adc3772e0127"},
    {"Local/ja-JP/XUIFrontEnd/Scene_CommonDLC.xzp", 254352, "247bafc4103471110e50abc8747b67d586275463"},
    {"Local/ko-KR/XUIFrontEnd/Scene_CommonDLC.xzp", 253968, "e7fcd25b0e0de70e2bcc3ee1992ddf0eebf5bd4d"},
    {"Local/pl-PL/XUIFrontEnd/Scene_CommonDLC.xzp", 257394, "e2846f5ea14c9199d1e1993c7190b1178fc2a9ff"},
    {"Local/sk-SK/XUIFrontEnd/Scene_CommonDLC.xzp", 257044, "7ee59e87a2f6361bcb7d179b90b9b6b1785edfc7"},
    {"Local/zh-TW/XUIFrontEnd/Scene_CommonDLC.xzp", 253582, "b266df51f23388bcd949a99fc75150ed4a48b06a"},
    {"Save/Cheat Mode.sav", 10453, "82c5408f3ad3278dcc8ba4cd7fc24830bb88cdc0"},
    {"Streaming/FullCity_DLCAgents.resblock", 8611840, "85022a3ef3bcfd1bb87ba5796f51abaaeb692e78"},
    {"Streaming/fullcity_0200_DLC.resblock", 2924544, "ba32477876bd5ed72818f01d8a1ca11c8b6d2bf3"},
    {"Street Racing.dff", 126058, "625912f8c728e0e9f91531ace0f649259dfae97f"},
    {"XUIFrontEnd/CheckpointTrophy.bik", 2411872, "f1fd0d937140ab0c20843aa2ba782dd9398d3ae1"},
    {"XUIFrontEnd/FootRaceTrophy.bik", 2411788, "b9cf5e089421d1121d69b34b56e881618c4c84de"},
    {"XUIFrontEnd/RoadRaceTrophy.bik", 2411676, "984273d5874d8bf56cc673a791ceb97272039816"},
    {"XUIFrontEnd/RocketTagTrophy.bik", 2411680, "ad1363b0c1460a38fecc8189fdadf87c8f6c3b44"},
    {"XUIFrontEnd/Scene.xzp", 369019, "edb649056198cd99afb764c443b734a5c7f9e815"},
    {"XUIFrontEnd/Scene_CommonDLC.xzp", 15807551, "0656b1b826ebbf0483475f7b9e4c1fb9f98858f2"},
    {"XUIFrontEnd/StockpileTrophy.bik", 2411640, "85d7b1b9cd0c71e4fd175b08fd847b571c08100d"},
    {"XUIFrontEnd/StreetRaceBronze.bik", 2416476, "9154f8737906ec18fc88a4b0a849cd50f626c245"},
    {"XUIFrontEnd/StreetRaceGold.bik", 2416416, "4ce9bfab49f6b9e841d529731047ae9d2b0b5ad2"},
    {"XUIFrontEnd/StreetRaceSilver.bik", 2411448, "fae852453f0524657eeaa84a3bdc8d5bbd4057a4"},
    {"dlc_boundshaders.bsh", 24956, "a4edd1e649e820d625005615ed8e7a6ca5bb85d7"},
    {"fullcity_0200_DLC.dff", 3707569, "4f82a26f2ef48cf06ca85c142241cf3dfcd2d6b7"},
    {"vfx_shaders_dlc.lst", 3584, "96f82c16d33a06cbf0ff9c94a6d06c48e1dead48"},
    {"vfx_shaders_dlc.spk", 44472, "77f4f80002c70d3f7a27510288ce7228702ee90f"},
    {"vfx_textures_dlc.lst", 1600, "bb5e0c0fa9e511f968a3e8a259ef1a5c30e73fc5"},
    {"vfx_textures_dlc.tpk", 928316, "1630580c91f943f918bf15317b036ac6b93d67a7"},
};

}  // namespace dlc_real_hashes
