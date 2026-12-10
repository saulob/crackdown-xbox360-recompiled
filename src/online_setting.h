#pragma once

namespace crackdown {

inline constexpr char kOnlineEnabledSetting[] = "crackdown_online_enabled";
inline constexpr bool kDefaultOnlineEnabled = false;
inline constexpr char kOnlineEnabledLabel[] = "Online play";
inline constexpr char kOnlineEnabledHelp[] =
    "Host and join co-op sessions with your friends using the game's own online menus. Players meet in the lobby; the "
    "game itself runs directly between your PCs whenever it can.";

inline constexpr char kOnlineNameSetting[] = "crackdown_online_name";
inline constexpr char kDefaultOnlineNameValue[] = "Player";
inline constexpr char kOnlineNameLabel[] = "Online name";
inline constexpr char kOnlineNameHelp[] = "What other players see: up to 16 letters, digits, - or _.";

inline constexpr char kOnlineLobbySetting[] = "crackdown_online_lobby_visible";
inline constexpr bool kDefaultOnlineLobby = false;
inline constexpr char kOnlineLobbyLabel[] = "Show me in Lobby";
inline constexpr char kOnlineLobbyOffHelp[] =
    "Enable this option to let other Crackdown players see your Online name and send you a friend request.";
inline constexpr char kOnlineLobbyOnHelp[] = "Other Crackdown players can see your Online name and send you a friend request.";

inline constexpr char kOnlinePingSetting[] = "crackdown_online_ping_display";
inline constexpr bool kDefaultOnlinePing = false;
inline constexpr char kOnlinePingLabel[] = "Ping display";
inline constexpr char kOnlinePingHelp[] = "Shows the round trip to the other player in game. F3 switches it while playing.";

inline constexpr char kOnlineConnectionTestSetting[] = "crackdown_online_connection_test";

// Developer and automated tests only: another online service. Unset, the game uses the production Worker.
inline constexpr char kOnlineServiceEnv[] = "CRACKDOWN_LOBBY";
// Set by tools/online-instance.ps1: this process is a named test instance and keeps its folder's identity.
inline constexpr char kOnlineInstanceEnv[] = "CRACKDOWN_ONLINE_INSTANCE";
// Developer only: STUN servers ("host:port,host:port" or "off") and UPnP ("0" or "1") of the Connection test.
inline constexpr char kStunServersEnv[] = "CRACKDOWN_STUN";
inline constexpr char kUpnpEnv[] = "CRACKDOWN_UPNP";

}  // namespace crackdown
