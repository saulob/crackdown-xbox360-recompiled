#include "audio_pcm_firewall.h"

#include <rex/ppc/context.h>
#include <rex/memory/mapped_ptr.h>

#include "guest_memory.h"

// Codegen midasm hook before the XAudioSubmitRenderDriverFrame call of the mixer callback.
void crackdown_audio_pcm_firewall(PPCRegister& samples) {
  uint8_t* base = crackdown::guest::Membase();
  uint8_t* frame = rex::memory::GuestPtr<uint8_t*>(base, samples.u32);
  crackdown::PcmFirewallCounts counts;
  crackdown::SanitizeBigEndianPcm(frame, crackdown::kPcmFirewallSamples, counts);
}
