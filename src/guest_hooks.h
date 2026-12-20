#pragma once

#include <cstdint>

#include <rex/ppc/context.h>

namespace crackdown::hooks {

using GuestFunction = void (*)(PPCContext&, uint8_t*);

// Replacements for guest functions. The host code behind them is the same in every recompiled guest; the bindings in
// guest_bindings_base.cpp and guest_bindings_tu6.cpp say which guest function each one replaces, and `original` is that
// function's own code.
void FilterPadState(PPCContext&, uint8_t*, GuestFunction original);
void FilterKeystroke(PPCContext&, uint8_t*, GuestFunction original);
void CameraConstructed(PPCContext&, uint8_t*, GuestFunction original);
void CameraFrustum(PPCContext&, uint8_t*, GuestFunction original);
void CameraProjection(PPCContext&, uint8_t*, GuestFunction original);
void CameraView(PPCContext&, uint8_t*, GuestFunction original);
void AudioBarrier(PPCContext&, uint8_t*, GuestFunction original);
void AudioResetEvent(PPCContext&, uint8_t*);
void AudioMixerCallback(PPCContext&, uint8_t*, GuestFunction original);
void WaveInstanceSetup(PPCContext&, uint8_t*, GuestFunction original);
void AudioReleaseHandle(PPCContext&, uint8_t*, GuestFunction original);

void DamageEntry(PPCContext&, uint8_t*, GuestFunction original);
void FireWeaponTracked(PPCContext&, uint8_t*, GuestFunction original);
void VehicleDamage(PPCContext&, uint8_t*, GuestFunction original);
void EngineTorque(PPCContext&, uint8_t*, GuestFunction original);
void WalkVelocity(PPCContext&, uint8_t*, GuestFunction original);
void JumpLaunch(PPCContext&, uint8_t*, GuestFunction original);

void CrtMemcpy(PPCContext&, uint8_t*, GuestFunction original);
void CrtMemmove(PPCContext&, uint8_t*, GuestFunction original);
void CrtMemset(PPCContext&, uint8_t*, GuestFunction original);

void EntityDestroyed(PPCContext&, uint8_t*, GuestFunction original);

void FrameLoop(PPCContext&, uint8_t*, GuestFunction original);
void SimulationUpdate(PPCContext&, uint8_t*, GuestFunction original);
void FrameDelta(PPCContext&, uint8_t*);
void TimingUpdate(PPCContext&, uint8_t*, GuestFunction original);
void FrameTimer(PPCContext&, uint8_t*, GuestFunction original);
void PresentInterval(PPCContext&, uint8_t*, GuestFunction original);
void SwapPacket(PPCContext&, uint8_t*, GuestFunction original);
void SwapCallback(PPCContext&, uint8_t*, GuestFunction original);
void SwapBuilder(PPCContext&, uint8_t*, GuestFunction original);

void GpuFence(PPCContext&, uint8_t*, GuestFunction original);
void GpuPoll(PPCContext&, uint8_t*, GuestFunction original);

void MenuPopupOpen(PPCContext&, uint8_t*, GuestFunction original);
void MenuPopupYes(PPCContext&, uint8_t*, GuestFunction original);
void MenuPopupNo(PPCContext&, uint8_t*, GuestFunction original);
void MenuPopupDestroyed(PPCContext&, uint8_t*, GuestFunction original);
void MenuStringById(PPCContext&, uint8_t*, GuestFunction original);
void MenuBlockDestroyed(PPCContext&, uint8_t*, GuestFunction original);

void AimUpdate(PPCContext&, uint8_t*, GuestFunction original);
void CameraUpdate(PPCContext&, uint8_t*, GuestFunction original);

void GameplayInput(PPCContext&, uint8_t*, GuestFunction original);

void TargetingInput(PPCContext&, uint8_t*, GuestFunction original);
void TargetLock(PPCContext&, uint8_t*, GuestFunction original);
void AimRay(PPCContext&, uint8_t*, GuestFunction original);
void FindBestTarget(PPCContext&, uint8_t*, GuestFunction original);

void EngineMovie(PPCContext&, uint8_t*, GuestFunction original);
void PlayVideo(PPCContext&, uint8_t*, GuestFunction original);
void SequenceFrame(PPCContext&, uint8_t*, GuestFunction original);

void ApplyLanguage(PPCContext&, uint8_t*, GuestFunction original);
void DlcDigestCheck(PPCContext&, uint8_t*, GuestFunction original);
void MusicSliderShown(PPCContext&, uint8_t*, GuestFunction original);
void VoiceSliderShown(PPCContext&, uint8_t*, GuestFunction original);
void VehicleAction(PPCContext&, uint8_t*, GuestFunction original);

void OrbConstructed(PPCContext&, uint8_t*, GuestFunction original);
void OrbDestroyed(PPCContext&, uint8_t*, GuestFunction original);
void OrbMapViewConstructed(PPCContext&, uint8_t*, GuestFunction original);
void OrbMapViewDestroyed(PPCContext&, uint8_t*, GuestFunction original);
void OrbFrontendScreenConstructed(PPCContext&, uint8_t*, GuestFunction original);
void OrbFrontendScreenDestroyed(PPCContext&, uint8_t*, GuestFunction original);
void OrbListDescriptorShown(PPCContext&, uint8_t*, GuestFunction original);
void OrbListDescriptorPosition(PPCContext&, uint8_t*, GuestFunction original);
void OrbMinimapProjection(PPCContext&, uint8_t*, GuestFunction original);

// Online play: the title's Xbox LIVE profile and session wrappers (online_live_hooks.cpp).
void LiveSigninState(PPCContext&, uint8_t*, GuestFunction original);
void LiveCheckPrivilege(PPCContext&, uint8_t*, GuestFunction original);
void LiveGetXuid(PPCContext&, uint8_t*, GuestFunction original);
void LiveGetName(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionCreate(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionDelete(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionLeave(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionStart(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionEnd(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionSearch(PPCContext&, uint8_t*, GuestFunction original);
void LiveSessionSearchById(PPCContext&, uint8_t*, GuestFunction original);
void LiveInviteAcceptedInfo(PPCContext&, uint8_t*, GuestFunction original);
void LiveShowFriends(PPCContext&, uint8_t*, GuestFunction original);
void LiveInviteSend(PPCContext&, uint8_t*, GuestFunction original);
void LiveShowGamercard(PPCContext&, uint8_t*, GuestFunction original);
void LiveSetContext(PPCContext&, uint8_t*, GuestFunction original);
void LiveSetProperty(PPCContext&, uint8_t*, GuestFunction original);
void LiveProfileState(PPCContext&, uint8_t*, GuestFunction original);
void LiveStoragePath(PPCContext&, uint8_t*, GuestFunction original);
void LiveStoragePathByXuid(PPCContext&, uint8_t*, GuestFunction original);
void LiveStorageDownload(PPCContext&, uint8_t*, GuestFunction original);
void LiveStorageUpload(PPCContext&, uint8_t*, GuestFunction original);
void LiveMarketplaceCounts(PPCContext&, uint8_t*, GuestFunction original);
void LiveFriendsEnumerator(PPCContext&, uint8_t*, GuestFunction original);
void LiveMuteListQuery(PPCContext&, uint8_t*);
void NetworkErrorRaised(PPCContext&, uint8_t*, GuestFunction original);
void HostNetworkGameAborted(PPCContext&, uint8_t*, GuestFunction original);
void HostAbortReceived(PPCContext&, uint8_t*, GuestFunction original);
void NetworkScreenLeave(PPCContext&, uint8_t*, GuestFunction original);
void OceanHeight(PPCContext&, uint8_t*, GuestFunction original);
void NetworkStart(PPCContext&, uint8_t*, GuestFunction original);
void NetworkStop(PPCContext&, uint8_t*, GuestFunction original);
void MultiplayerMenuBuilt(PPCContext&, uint8_t*, GuestFunction original);
void LiveEnumerate(PPCContext&, uint8_t*, GuestFunction original);
void StartupScreenStep(PPCContext&, uint8_t*, GuestFunction original);
void StartupSaveStep(PPCContext&, uint8_t*, GuestFunction original);

// Online play: the title's XNet and socket imports (online_net_hooks.cpp).
void NetCreateKey(PPCContext&, uint8_t*, GuestFunction original);
void NetKeyRegistration(PPCContext&, uint8_t*, GuestFunction original);
void NetXnAddrToInAddr(PPCContext&, uint8_t*, GuestFunction original);
void NetInAddrToXnAddr(PPCContext&, uint8_t*, GuestFunction original);
void NetConnect(PPCContext&, uint8_t*, GuestFunction original);
void NetConnectStatus(PPCContext&, uint8_t*, GuestFunction original);
void NetTitleXnAddr(PPCContext&, uint8_t*, GuestFunction original);
void NetQosListen(PPCContext&, uint8_t*, GuestFunction original);
void NetQosLookup(PPCContext&, uint8_t*, GuestFunction original);
void NetQosRelease(PPCContext&, uint8_t*, GuestFunction original);
void SockSocket(PPCContext&, uint8_t*, GuestFunction original);
void SockClose(PPCContext&, uint8_t*, GuestFunction original);
void SockShutdown(PPCContext&, uint8_t*, GuestFunction original);
void SockIoctl(PPCContext&, uint8_t*, GuestFunction original);
void SockSetOption(PPCContext&, uint8_t*, GuestFunction original);
void SockGetOption(PPCContext&, uint8_t*, GuestFunction original);
void SockGetName(PPCContext&, uint8_t*, GuestFunction original);
void SockGetPeerName(PPCContext&, uint8_t*, GuestFunction original);
void SockBind(PPCContext&, uint8_t*, GuestFunction original);
void SockConnect(PPCContext&, uint8_t*, GuestFunction original);
void SockListen(PPCContext&, uint8_t*, GuestFunction original);
void SockAccept(PPCContext&, uint8_t*, GuestFunction original);
void SockSelect(PPCContext&, uint8_t*, GuestFunction original);
void SockRecv(PPCContext&, uint8_t*, GuestFunction original);
void SockRecvFrom(PPCContext&, uint8_t*, GuestFunction original);
void SockSend(PPCContext&, uint8_t*, GuestFunction original);
void SockSendTo(PPCContext&, uint8_t*, GuestFunction original);
void SockEventSelect(PPCContext&, uint8_t*, GuestFunction original);
void SockLastError(PPCContext&, uint8_t*, GuestFunction original);
void SockWaitForEvents(PPCContext&, uint8_t*, GuestFunction original);

// Guest functions the hooks call that no hook replaces; each build's bindings supply their own (GuestImage::calls).
struct GuestCalls {
  GuestFunction movie_singleton;
  GuestFunction sequence_advance;
  GuestFunction session_options;  // the game's options singleton; +92 holds the session privacy option
  GuestFunction option_value;     // reads that option
  // Title Update 6 only, null in the base game: the DLC feature singleton and its rule (object, features in use,
  // resources) that every feature in use has its resources.
  GuestFunction dlc_features;
  GuestFunction dlc_covers;
  // The network error dialog, its OK handler and the leave to the main menu that handler runs outside a game.
  GuestFunction network_error_dialog;
  GuestFunction accept_network_error;
  GuestFunction leave_network_game;
  // The click handler the host/join popup attaches to its Local Network button.
  uint32_t lan_menu_handler;
};

}  // namespace crackdown::hooks
