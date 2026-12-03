#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

#include "guest_hooks.h"
#include "settings.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif


namespace {

bool RaiseNativeAudioPriority() {
#if defined(_WIN32)
  return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) != 0;
#else
  sched_param param{};
  param.sched_priority = 10;
  return pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) == 0;
#endif
}

}  // namespace

// The XAudio client callback runs on the audio worker thread. That thread requests scheduling priority once.
void crackdown::hooks::AudioMixerCallback(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  thread_local bool requested = false;
  if (!requested && crackdown::Settings().native_audio_mixer_priority.Get()) {
    requested = true;
    if (RaiseNativeAudioPriority()) {
      REXLOG_INFO("native_audio_mixer_priority: raised the audio mixer thread priority");
    } else {
      REXLOG_INFO("native_audio_mixer_priority: native audio scheduling unavailable");
    }
  }
  original(ctx, base);
}
