#include "coop_ocean.h"

#include "guest_hooks.h"

void crackdown::hooks::OceanHeight(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  ocean::LockstepHeight(ctx, base, Layout(), [&] { original(ctx, base); });
}
