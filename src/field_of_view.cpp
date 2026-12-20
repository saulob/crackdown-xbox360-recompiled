#include "field_of_view.h"

#include "guest_hooks.h"

void crackdown::hooks::CameraFrustum(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  fov::SimulatedView(base, Layout(), ctx.r3.u32, fov::ActiveScale(), [&] { original(ctx, base); });
}

void crackdown::hooks::CameraProjection(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  fov::SimulatedView(base, Layout(), ctx.r3.u32, fov::ActiveScale(), [&] { original(ctx, base); });
}

void crackdown::hooks::CameraView(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  fov::DrawnView(base, Layout(), ctx.r3.u32, fov::ActiveScale(), [&] { original(ctx, base); });
}
