// The Havok objects around the game's character proxy, for tests/character_proxy_guest_tests.cpp. Every guest routine
// that runs is the game's own (the run roles of tests/guest/character_proxy_*.guest). This header only lays out the
// objects their constructors would have built, seeds the image words they read, and stands in for the parts of
// hkWorld the tests do not execute; those are the functions marked "Simulated".
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

#include "be_bytes.h"
#include "guest/guest_world.h"

namespace proxy_world {

using namespace guest_test;

// hkRigidBody: the game allocates 196 bytes (li r4,196 before every constructor call). The pool rounds it and the
// 256-byte motion to one size class, so freed bodies and freed motions share one free list.
inline constexpr uint32_t kRigidBodyBytes = 196;
inline constexpr uint32_t kMotionBytes = 256;
inline constexpr uint32_t kCinfoBytes = 192;
inline constexpr uint32_t kMemSize = 4;
inline constexpr uint32_t kRefCount = 6;
inline constexpr uint32_t kWorldObjectWorld = 8;
inline constexpr uint32_t kWorldObjectProperties = 68;
inline constexpr uint32_t kPropertyBytes = 16;
inline constexpr uint32_t kCharacterProxyProperty = 0x1300;
inline constexpr uint32_t kEntityCollidable = 16;
inline constexpr uint32_t kCollidableMotionState = 12;
inline constexpr uint32_t kCollidableOwnerOffset = 16;
inline constexpr uint32_t kCollidableType = 24;
inline constexpr uint32_t kTypeEntity = 1;
inline constexpr uint32_t kTypePhantom = 2;
inline constexpr uint32_t kEntityMotion = 80;
inline constexpr uint32_t kEntityIsland = 84;
inline constexpr uint32_t kEntityFriction = 92;
inline constexpr uint32_t kEntityRestitution = 96;
inline constexpr uint32_t kEntityFixed = 146;
inline constexpr uint32_t kEntityListeners = 172;
inline constexpr uint32_t kListenerCapacity = 8;
// Capacity words of the arrays ~hkEntity and ~hkWorldObject hand back to thread memory unless DONT_DEALLOCATE is set.
inline constexpr uint32_t kEntityArrayCapacities[] = {64, 76, 112, 124, 136, 156, 168, 192};
inline constexpr uint32_t kDontDeallocate = 0x80000000u;
inline constexpr uint32_t kCinfoFriction = 156;
inline constexpr uint32_t kCinfoRestitution = 160;
inline constexpr uint32_t kMotionCenterOfMass = 96;
inline constexpr uint32_t kMotionInverseMass = 192;
inline constexpr uint32_t kApplyPointImpulseSlot = 0x60;

inline constexpr uint32_t kProxyEntityListener = 8;
inline constexpr uint32_t kProxyPhantomListener = 12;
inline constexpr uint32_t kProxyNormalScale = 96;
inline constexpr uint32_t kProxyManifold = 116;
inline constexpr uint32_t kProxyListeners = 128;
inline constexpr uint32_t kProxyBodies = 140;
inline constexpr uint32_t kProxyPhantoms = 152;
inline constexpr uint32_t kArrayData = 0;
inline constexpr uint32_t kArraySize = 4;
inline constexpr uint32_t kArrayCapacity = 8;
inline constexpr uint32_t kPointBytes = 48;
inline constexpr uint32_t kPointNormal = 16;
inline constexpr uint32_t kPointCollidable = 40;
inline constexpr uint32_t kObjectInteractionBody = 48;

inline constexpr uint32_t kWorldOperationQueue = 128;
inline constexpr uint32_t kWorldPendingOperations = 132;
inline constexpr uint32_t kWorldCriticalOperations = 136;
inline constexpr uint32_t kQueueWorld = 12;
inline constexpr uint32_t kOperationBytes = 20;
inline constexpr uint32_t kOperationRemoveEntity = 2;
inline constexpr uint32_t kOperationEntity = 4;

inline constexpr uint32_t kTlsThreadMemory = 4;
inline constexpr uint32_t kThreadMemoryCursor = 32;
inline constexpr uint32_t kThreadMemoryEnd = 44;
inline constexpr uint32_t kThreadMemoryBytes = 0x10000;

// Call targets the tests answer themselves. None is a guest address that holds code.
inline constexpr uint32_t kPageAllocatorMarker = 0x83F00000u;
inline constexpr uint32_t kNopMarker = 0x83F00004u;
inline constexpr uint32_t kThreadMemoryMarker = 0x83F00008u;
inline constexpr uint32_t kContactAddedMarker = 0x83F00010u;
inline constexpr uint32_t kContactRemovedMarker = 0x83F00014u;
inline constexpr uint32_t kCharacterInteractionMarker = 0x83F00018u;
inline constexpr uint32_t kObjectInteractionMarker = 0x83F0001Cu;

inline constexpr uint32_t kDefaultRestitution = 0x3ECCCCCDu;

struct ImageWord {
  uint32_t address;
  uint32_t bits;
};

// The float constants the proxy, the manifold metric and hkRigidBodyCinfo's constructor read, as each image holds them.
inline constexpr ImageWord kBaseImage[] = {
    {0x82000A90u, 0x3F800000u}, {0x82000B7Cu, 0x43480000u}, {0x82000B88u, 0x41200000u}, {0x82000BA4u, 0x3DCCCCCDu},
    {0x82000BACu, 0x3F000000u}, {0x82000E2Cu, 0xBF800000u}, {0x82001978u, 0x3D4CCCCDu}, {0x820491D0u, 0x3ECCCCCDu},
    {0x82047588u, 0x3F8CCCCDu}, {0x8204EA84u, 0x7F7FFFFFu}, {0x82070E6Cu, 0x3ECCCCCDu}, {0x820ED5B0u, 0xBF666666u},
    {0x820ED650u, 0x4F800000u}, {0x820ED71Cu, 0xB4000000u}, {0x820EDA30u, 0xBF333333u},
};
inline constexpr ImageWord kTitleUpdate6Image[] = {
    {0x82000A90u, 0x3F800000u}, {0x82000B7Cu, 0x43480000u}, {0x82000B88u, 0x41200000u}, {0x82000BA4u, 0x3DCCCCCDu},
    {0x82000BACu, 0x3F000000u}, {0x82000E2Cu, 0xBF800000u}, {0x82001980u, 0x3D4CCCCDu}, {0x820491F0u, 0x3ECCCCCDu},
    {0x8204759Cu, 0x3F8CCCCDu}, {0x8204EAA4u, 0x7F7FFFFFu}, {0x82070FF0u, 0x3ECCCCCDu}, {0x820F7F28u, 0xBF666666u},
    {0x820F7FCCu, 0x4F800000u}, {0x820F80A0u, 0xB4000000u}, {0x820F83C8u, 0xBF333333u},
};

// The vtable words the real code calls through, copied from hkPoolMemory, the dynamic motion and hkRigidBody.
inline constexpr ImageWord kVtableWords[] = {
    {kPoolVtable + 16, kPoolAllocateAddress},          {kPoolVtable + 20, kPoolFreeAddress},
    {kDynamicMotionVtable + 0, kMotionDeleteAddress}, {kDynamicMotionVtable + 8, kMotionTypeAddress},
    {kDynamicMotionVtable + kApplyPointImpulseSlot, kApplyPointImpulseAddress},
    {kRigidBodyVtable + 0, kRigidBodyDeleteAddress},
};

struct IndirectCall {
  uint32_t target = 0;
  uint32_t lr = 0;
  uint32_t ctr = 0;
  uint32_t r3 = 0;
  uint32_t r27 = 0;
  uint32_t r28 = 0;
  uint32_t r29 = 0;
};

struct World {
  uint8_t* base = nullptr;
  uint32_t next = kHeap;
  uint32_t high = kHeap;
  uint32_t tls = 0;
  uint32_t pool = 0;
  uint32_t world = 0;
  uint32_t queue = 0;
  uint32_t island = 0;
  uint32_t cinfo = 0;
  uint32_t proxy = 0;
  uint32_t listener = 0;
  uint32_t step_info = 0;
  uint32_t gravity = 0;
  std::vector<uint32_t> live;
  std::vector<uint32_t> activated;
  std::vector<uint32_t> thread_freed;
  std::vector<uint32_t> impulses;
  std::vector<IndirectCall> invalid;
  std::vector<char> events;
  std::function<void(PPCContext&, uint32_t)> on_contact_added;
  std::function<void(PPCContext&, uint32_t)> on_object_interaction;
  std::function<void(PPCContext&, uint32_t)> on_invalid;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return crackdown::LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { crackdown::StoreBE32(At(address), 0, value); }
  uint32_t Load16(uint32_t address) const { return uint32_t(At(address)[0]) << 8 | At(address)[1]; }
  void Store16(uint32_t address, uint32_t value) const {
    At(address)[0] = uint8_t(value >> 8);
    At(address)[1] = uint8_t(value);
  }
  uint8_t LoadByte(uint32_t address) const { return *At(address); }
  void StoreByte(uint32_t address, uint8_t value) const { *At(address) = value; }
  void StoreF(uint32_t address, float value) const { Store(address, std::bit_cast<uint32_t>(value)); }
  float LoadF(uint32_t address) const { return std::bit_cast<float>(Load(address)); }
  uint32_t Bump(uint32_t bytes, uint32_t align = 16) {
    const uint32_t block = (next + align - 1) & ~(align - 1);
    next = block + bytes;
    if (next > high) high = next;
    if (next > kHeap + kHeapBytes) GuestUnexpected("test heap exhausted");
    return block;
  }
  bool IsLive(uint32_t entity) const {
    for (const uint32_t e : live) {
      if (e == entity) return true;
    }
    return false;
  }
};

inline World g;

using GuestFunction = void (*)(PPCContext&, uint8_t*);

// A frame for a nested call: below the caller's stack pointer, with the caller's thread pointer.
inline PPCContext Frame(const PPCContext* at) {
  if (at) return *at;
  PPCContext ctx = Registers(0);
  ctx.r13.u64 = g.tls;
  return ctx;
}

inline uint32_t Call(GuestFunction function, const PPCContext* at, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0) {
  PPCContext ctx = Frame(at);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  function(ctx, g.base);
  return ctx.r3.u32;
}

inline uint32_t PoolAllocate(uint32_t bytes) { return Call(pool_allocate, nullptr, g.pool, bytes); }

// The removeReference every caller inlines: memSize 0 marks an object the heap does not own.
inline bool Release(const PPCContext* at, uint32_t object) {
  if (g.Load16(object + kMemSize) == 0) return false;
  const uint32_t count = (g.Load16(object + kRefCount) - 1) & 0xFFFF;
  g.Store16(object + kRefCount, count);
  if (count != 0) return false;
  PPCContext ctx = Frame(at);
  ctx.r3.u64 = object;
  ctx.r4.u64 = 1;
  ctx.ctr.u64 = g.Load(g.Load(object));
  GuestIndirectCall(ctx, g.base, ctx.ctr.u32);
  return true;
}

inline uint32_t EntityOfCollidable(uint32_t collidable) {
  if (collidable == 0 || g.LoadByte(collidable + kCollidableType) != kTypeEntity) return 0;
  return collidable + g.Load(collidable + kCollidableOwnerOffset);
}

inline uint32_t EntityOfPoint(uint32_t point) { return EntityOfCollidable(g.Load(point + kPointCollidable)); }

inline uint32_t ManifoldCount() { return g.Load(g.proxy + kProxyManifold + kArraySize); }
inline uint32_t ManifoldPoint(uint32_t i) { return g.Load(g.proxy + kProxyManifold) + i * kPointBytes; }
inline uint32_t BodyCount() { return g.Load(g.proxy + kProxyBodies + kArraySize); }
inline uint32_t Body(uint32_t i) { return g.Load(g.Load(g.proxy + kProxyBodies) + i * 4); }

inline bool HasListener(uint32_t entity, uint32_t listener) {
  const uint32_t data = g.Load(entity + kEntityListeners);
  const uint32_t count = g.Load(entity + kEntityListeners + kArraySize);
  for (uint32_t i = 0; i < count; ++i) {
    if (g.Load(data + i * 4) == listener) return true;
  }
  return false;
}

inline uint32_t Array(uint32_t capacity, uint32_t element_bytes) {
  const uint32_t header = g.Bump(12);
  g.Store(header + kArrayData, g.Bump(capacity * element_bytes));
  g.Store(header + kArraySize, 0);
  g.Store(header + kArrayCapacity, kDontDeallocate | capacity);
  return header;
}

inline void PlaceArray(uint32_t at, uint32_t capacity, uint32_t element_bytes) {
  const uint32_t header = Array(capacity, element_bytes);
  std::memcpy(g.At(at), g.At(header), 12);
}

inline uint32_t Vtable(std::initializer_list<std::pair<uint32_t, uint32_t>> slots) {
  const uint32_t vtable = g.Bump(0x40);
  for (const auto& [slot, target] : slots) g.Store(vtable + slot, target);
  return vtable;
}

// The game's process-wide Havok state: the pool hkBaseSystem installs, one thread memory, a world with its operation
// queue, and one character proxy with the game's listener registered.
inline void Reset() {
  std::memset(g.At(kHeap), 0, g.high - kHeap);
  std::memset(g.At(0), 0, 0x10000);
  const std::span<const ImageWord> constants = kTitleUpdate6 ? std::span<const ImageWord>(kTitleUpdate6Image)
                                                             : std::span<const ImageWord>(kBaseImage);
  for (const ImageWord& w : constants) g.Store(w.address, w.bits);
  for (const ImageWord& w : kVtableWords) g.Store(w.address, w.bits);
  g.Store(kPageAllocatorSlot, kPageAllocatorMarker);
  uint8_t* const base = g.base;
  const uint32_t high = g.high;
  g = World{};
  g.base = base;
  g.high = high;

  g.tls = g.Bump(16);
  const uint32_t block = g.Bump(16);
  const uint32_t thread_memory = g.Bump(64);
  const uint32_t buffer = g.Bump(kThreadMemoryBytes);
  g.Store(g.tls, block);
  g.Store(block + kTlsThreadMemory, thread_memory);
  g.Store(thread_memory, Vtable({{12, kThreadMemoryMarker}, {16, kThreadMemoryMarker}}));
  g.Store(thread_memory + kThreadMemoryCursor, buffer);
  g.Store(thread_memory + kThreadMemoryEnd, buffer + kThreadMemoryBytes);

  g.pool = g.Bump(840);
  Call(pool_construct, nullptr, g.pool);
  g.Store(kHkMemoryGlobal, g.pool);

  g.world = g.Bump(0x100);
  g.queue = g.Bump(0x40);
  PlaceArray(g.queue, 32, kOperationBytes);
  g.Store(g.queue + kQueueWorld, g.world);
  g.Store(g.world + kWorldOperationQueue, g.queue);
  g.island = g.Bump(0x40);
  g.cinfo = g.Bump(kCinfoBytes);

  g.proxy = g.Bump(0x100);
  g.Store(g.proxy + kProxyEntityListener, Vtable({{8, kEntityRemovedAddress}, {16, kNopMarker}}));
  g.Store(g.proxy + kProxyPhantomListener, Vtable({{8, kNopMarker}, {16, kNopMarker}}));
  g.StoreF(g.proxy + kProxyNormalScale, 1.0f);
  PlaceArray(g.proxy + kProxyManifold, 16, kPointBytes);
  PlaceArray(g.proxy + kProxyListeners, 4, 4);
  PlaceArray(g.proxy + kProxyBodies, 16, 4);
  PlaceArray(g.proxy + kProxyPhantoms, 16, 4);
  g.listener = g.Bump(16);
  g.Store(g.listener, Vtable({{8, kContactAddedMarker},
                              {12, kContactRemovedMarker},
                              {16, kCharacterInteractionMarker},
                              {20, kObjectInteractionMarker}}));
  g.Store(g.Load(g.proxy + kProxyListeners), g.listener);
  g.Store(g.proxy + kProxyListeners + kArraySize, 1);

  g.step_info = g.Bump(16);
  g.gravity = g.Bump(16);
  g.StoreF(g.gravity + 4, -9.81f);
}

// Simulated: what the game's body creation leaves (allocation through hkMemory, the hkRigidBody and motion
// constructors, hkWorld::addEntity). The material comes from the game's own hkRigidBodyCinfo constructor; the
// hkRigidBody constructor copies its friction and restitution to +92 and +96.
inline uint32_t CreateBody(float x, bool fixed = false) {
  const uint32_t motion = PoolAllocate(kMotionBytes);
  std::memset(g.At(motion), 0, kMotionBytes);
  g.Store(motion, kDynamicMotionVtable);
  g.Store16(motion + kMemSize, kMotionBytes);
  g.Store16(motion + kRefCount, 1);
  g.StoreF(motion + kMotionCenterOfMass, x);
  g.StoreF(motion + kMotionInverseMass, 1.0f);

  const uint32_t entity = PoolAllocate(kRigidBodyBytes);
  std::memset(g.At(entity), 0, kRigidBodyBytes);
  g.Store(entity, kRigidBodyVtable);
  g.Store16(entity + kMemSize, kRigidBodyBytes);
  g.Store16(entity + kRefCount, 1);
  std::memset(g.At(g.cinfo), 0, kCinfoBytes);
  Call(rigid_body_info, nullptr, g.cinfo);
  g.Store(entity + kEntityFriction, g.Load(g.cinfo + kCinfoFriction));
  g.Store(entity + kEntityRestitution, g.Load(g.cinfo + kCinfoRestitution));
  const uint32_t collidable = entity + kEntityCollidable;
  g.Store(collidable + kCollidableMotionState, motion + 16);
  g.Store(collidable + kCollidableOwnerOffset, entity - collidable);
  g.StoreByte(collidable + kCollidableType, kTypeEntity);
  g.Store(entity + kEntityMotion, motion);
  g.Store(entity + kEntityIsland, g.island);
  g.StoreByte(entity + kEntityFixed, fixed ? 1 : 0);
  for (const uint32_t capacity : kEntityArrayCapacities) g.Store(entity + capacity, kDontDeallocate);
  g.Store(entity + kEntityListeners, g.Bump(kListenerCapacity * 4));
  g.Store(entity + kEntityListeners + kArrayCapacity, kListenerCapacity);

  g.Store(entity + kWorldObjectWorld, g.world);
  g.Store16(entity + kRefCount, 2);
  g.live.push_back(entity);
  return entity;
}

// Simulated: the unlocked hkWorld::removeEntity, reduced to what the proxy can observe. The real one also takes the
// body out of its island and the broadphase; it fires the entity listeners and drops the world's reference as here.
inline void RemoveNow(const PPCContext* at, uint32_t entity) {
  Call(fire_entity_removed, at, entity);
  g.Store(entity + kWorldObjectWorld, 0);
  Release(at, entity);
}

// While the world's critical operations are locked the game's own hkWorld::removeEntity queues the removal, and the
// queue takes a reference that keeps the body alive until the flush.
inline void Remove(const PPCContext* at, uint32_t entity) {
  if (g.Load(g.world + kWorldCriticalOperations) == 0) {
    RemoveNow(at, entity);
    return;
  }
  const uint32_t result = g.Bump(16);
  Call(world_remove_entity, at, result, g.world, entity);
}

// What the game's teardown does: remove the body from the world, then drop its own reference.
inline void Destroy(const PPCContext* at, uint32_t entity) {
  Remove(at, entity);
  Release(at, entity);
}

inline void LockCriticalOperations() { g.Store(g.world + kWorldCriticalOperations, 1); }

// Simulated: hkWorld's flush of the pending operations once the lock drops to zero (only removals are queued here).
inline void UnlockAndFlush() {
  g.Store(g.world + kWorldCriticalOperations, 0);
  const uint32_t data = g.Load(g.queue + kArrayData);
  const uint32_t count = g.Load(g.queue + kArraySize);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t op = data + i * kOperationBytes;
    if (g.LoadByte(op) != kOperationRemoveEntity) GuestUnexpected("unexpected pending operation");
    const uint32_t entity = g.Load(op + kOperationEntity);
    RemoveNow(nullptr, entity);
    Release(nullptr, entity);
  }
  g.Store(g.queue + kArraySize, 0);
  g.Store(g.world + kWorldPendingOperations, g.Load(g.world + kWorldPendingOperations) - count);
}

// One contact as the collision detector reports it: the normal turned by `angle` degrees around z.
inline void WritePoint(uint32_t point, uint32_t collidable, float angle) {
  std::memset(g.At(point), 0, kPointBytes);
  const float radians = angle * 0.017453292f;
  g.StoreF(point + kPointNormal + 0, std::sin(radians));
  g.StoreF(point + kPointNormal + 4, std::cos(radians));
  g.StoreF(point + kPointNormal + 12, 0.05f);
  g.Store(point + kPointCollidable, collidable);
}

struct Contact {
  uint32_t collidable;
  float angle;
};

inline void UpdateManifold(std::span<const Contact> contacts) {
  const uint32_t collector = g.Bump(32);
  const uint32_t points = g.Bump(uint32_t(contacts.size()) * kPointBytes + 16);
  for (size_t i = 0; i < contacts.size(); ++i) {
    WritePoint(points + uint32_t(i) * kPointBytes, contacts[i].collidable, contacts[i].angle);
  }
  g.Store(collector + 16, points);
  g.Store(collector + 20, uint32_t(contacts.size()));
  const uint32_t closest = g.Bump(32);
  Call(update_manifold, nullptr, g.proxy, collector, closest);
}

// A manifold point placed without update_manifold, for collidables it does not register (phantoms).
inline void PlaceManifoldPoint(uint32_t collidable, float angle) {
  const uint32_t count = ManifoldCount();
  WritePoint(ManifoldPoint(count), collidable, angle);
  g.Store(g.proxy + kProxyManifold + kArraySize, count + 1);
}

inline void SurfaceStep(float dt) {
  g.StoreF(g.step_info + 8, dt);
  g.StoreF(g.step_info + 12, 1.0f / dt);
  Call(surface_interactions, nullptr, g.proxy, g.step_info, g.gravity);
}

// Routes a guest indirect call: the game's functions run, the tests' markers answer, anything else is the call the
// SDK refuses ("Call to invalid or unregistered function").
inline void Dispatch(PPCContext& ctx, uint32_t target) {
  switch (target) {
    case kPoolAllocateAddress:
      pool_allocate(ctx, g.base);
      return;
    case kPoolFreeAddress:
      pool_free(ctx, g.base);
      return;
    case kRigidBodyDeleteAddress: {
      const uint32_t entity = ctx.r3.u32;
      for (size_t i = 0; i < g.live.size(); ++i) {
        if (g.live[i] == entity) {
          g.live.erase(g.live.begin() + ptrdiff_t(i));
          break;
        }
      }
      rigid_body_delete(ctx, g.base);
      return;
    }
    case kMotionDeleteAddress:
      motion_delete(ctx, g.base);
      return;
    case kMotionTypeAddress:
      motion_type(ctx, g.base);
      return;
    case kApplyPointImpulseAddress:
      g.impulses.push_back(ctx.r3.u32);
      apply_point_impulse(ctx, g.base);
      return;
    case kEntityRemovedAddress:
      entity_removed(ctx, g.base);
      return;
    case kPageAllocatorMarker:
      ctx.r3.u64 = g.Bump(ctx.r3.u32, ctx.r4.u32);
      return;
    case kNopMarker:
      return;
    case kThreadMemoryMarker:
      GuestUnexpected("thread memory exhausted");
    case kContactAddedMarker:
      g.events.push_back('A');
      if (g.on_contact_added) g.on_contact_added(ctx, EntityOfPoint(ctx.r4.u32));
      return;
    case kContactRemovedMarker:
      g.events.push_back('R');
      return;
    case kCharacterInteractionMarker:
      g.events.push_back('C');
      return;
    case kObjectInteractionMarker:
      g.events.push_back('O');
      if (g.on_object_interaction) g.on_object_interaction(ctx, g.Load(ctx.r5.u32 + kObjectInteractionBody));
      return;
    default:
      g.invalid.push_back({target, uint32_t(ctx.lr), ctx.ctr.u32, ctx.r3.u32, ctx.r27.u32, ctx.r28.u32, ctx.r29.u32});
      if (g.on_invalid) g.on_invalid(ctx, target);
      return;
  }
}

}  // namespace proxy_world
