// The game's character proxy (tests/guest/character_proxy_*.guest) through Havok's own object lifecycle. Guest code
// that runs: applySurfaceInteractions, updateManifold with its point metric, entity listener add/remove, the proxy's
// entityRemovedCallback, fireEntityRemoved/Deleted, hkWorld::removeEntity while locked and its operation queue,
// hkRigidBodyCinfo's constructor, the hkRigidBody/hkEntity/hkWorldObject/motion destructors, hkPoolMemory, activate
// and applyPointImpulse. Simulated (tests/guest/character_proxy_world.h): object layout at creation, the unlocked world
// removal, the queue flush, world activation, and the game's listener, whose callbacks run the action a test picks.
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "crash_dump.h"
#include "crash_report.h"
#include "guest/character_proxy_world.h"
#include "guest_fault_format.h"
#include "guest_function_lookup.h"

#ifdef _WIN32
#include <shellapi.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace proxy_world;

namespace {

constexpr uint32_t kCallSite = kImpulseCallSite - 4;
constexpr float kStep60 = 1.0f / 60.0f;
constexpr float kStep30 = 1.0f / 30.0f;
constexpr uint32_t kChildGuestThread = 7;

Contact On(uint32_t entity, float angle = 0.0f) { return {entity + kEntityCollidable, angle}; }

bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

size_t CountOf(const std::string& text, const std::string& needle) {
  size_t count = 0;
  for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++count;
  return count;
}

std::string Hex8(uint32_t value) {
  char text[16];
  std::snprintf(text, sizeof(text), "0x%08X", value);
  return text;
}

void TestNewContactIsRegisteredAndPushed() {
  std::printf("a new contact registers the proxy on the body; each step at 30 or 60 FPS activates and pushes it\n");
  Reset();
  const uint32_t body = CreateBody(1.0f);
  const Contact contact[] = {On(body)};
  UpdateManifold(contact);
  CHECK(ManifoldCount() == 1 && EntityOfPoint(ManifoldPoint(0)) == body);
  CHECK(BodyCount() == 1 && Body(0) == body);
  CHECK(HasListener(body, g.proxy + kProxyEntityListener));
  CHECK(g.events == std::vector<char>{'A'});
  SurfaceStep(kStep60);
  CHECK(g.events == (std::vector<char>{'A', 'O'}));
  CHECK(g.invalid.empty());
  CHECK(g.impulses.size() == 1 && g.impulses[0] == g.Load(body + kEntityMotion));
  CHECK(g.activated.size() == 1 && g.activated[0] == g.island);
  UpdateManifold(contact);
  CHECK(ManifoldCount() == 1 && BodyCount() == 1);
  SurfaceStep(kStep30);
  CHECK(g.impulses.size() == 2 && g.invalid.empty());
  CHECK(g.Load(body + kEntityRestitution) == kDefaultRestitution);
}

// characterInteraction only runs for owners carrying property 0x1300, which hkCharacterProxy::updateFromCinfo puts on
// every proxy's own phantom: it is the character-against-character callback, and phantoms get no impulse.
void TestFixedBodyAndCharacterPhantomGetNoImpulse() {
  std::printf("a fixed body and another character's phantom are neither activated nor pushed\n");
  Reset();
  const uint32_t fixed = CreateBody(1.0f, true);
  const Contact contact[] = {On(fixed)};
  UpdateManifold(contact);
  SurfaceStep(kStep60);
  CHECK(g.impulses.empty() && g.activated.empty() && g.invalid.empty());
  CHECK(g.events == std::vector<char>{'A'});

  Reset();
  const uint32_t phantom = g.Bump(0x100);
  const uint32_t collidable = phantom + kEntityCollidable;
  g.Store(collidable + kCollidableOwnerOffset, phantom - collidable);
  g.StoreByte(collidable + kCollidableType, kTypePhantom);
  const uint32_t property = g.Bump(kPropertyBytes);
  g.Store(property, kCharacterProxyProperty);
  g.Store(property + 12, g.Bump(0x100));
  g.Store(phantom + kWorldObjectProperties, property);
  g.Store(phantom + kWorldObjectProperties + kArraySize, 1);
  PlaceManifoldPoint(collidable, 0.0f);
  SurfaceStep(kStep60);
  CHECK(g.impulses.empty() && g.activated.empty() && g.invalid.empty());
  CHECK(g.events == std::vector<char>{'C'});
}

void TestRemovalInObjectInteractionKeepsTheBody() {
  std::printf("removing a body still held by the game inside objectInteraction is safe\n");
  Reset();
  const uint32_t body = CreateBody(1.0f);
  const Contact contact[] = {On(body)};
  UpdateManifold(contact);
  g.on_object_interaction = [](PPCContext& ctx, uint32_t entity) { Remove(&ctx, entity); };
  SurfaceStep(kStep60);
  CHECK(g.IsLive(body));
  CHECK(ManifoldCount() == 0 && BodyCount() == 0);
  CHECK(!HasListener(body, g.proxy + kProxyEntityListener));
  CHECK(g.impulses.size() == 1 && g.impulses[0] == g.Load(body + kEntityMotion));
  CHECK(g.activated.empty());
  CHECK(g.invalid.empty());
}

struct Scene {
  uint32_t body;
  uint32_t motion;
  uint32_t debris;
};

// The proxy reads the body and its motion slot before the listeners and calls slot 0x60 after them. A body the game
// destroys in objectInteraction is gone in between: its motion went back to the pool first, so the motion's first word
// links to the block freed before it. When that block is a rigid body freed earlier, word 0x60 of it is the
// restitution hkRigidBodyCinfo defaults to, 0.4f.
Scene DestroyedBodyScene() {
  Reset();
  Scene s;
  s.body = CreateBody(1.0f);
  s.motion = g.Load(s.body + kEntityMotion);
  s.debris = CreateBody(2.0f);
  const Contact contact[] = {On(s.body)};
  UpdateManifold(contact);
  Destroy(nullptr, s.debris);
  g.on_object_interaction = [](PPCContext& ctx, uint32_t entity) { Destroy(&ctx, entity); };
  return s;
}

void TestDestroyInObjectInteractionCallsTheRestitution() {
  std::printf("destroying the body inside objectInteraction makes the impulse call 0x3ECCCCCD at the crash site\n");
  const Scene s = DestroyedBodyScene();
  SurfaceStep(kStep60);
  CHECK(!g.IsLive(s.body));
  CHECK(ManifoldCount() == 0 && BodyCount() == 0);
  CHECK(g.impulses.empty() && g.activated.empty());
  CHECK(g.invalid.size() == 1);
  if (g.invalid.size() != 1) return;
  const IndirectCall& call = g.invalid[0];
  CHECK(call.target == kDefaultRestitution);
  CHECK(call.ctr == kDefaultRestitution);
  CHECK(call.lr == kImpulseCallSite);
  CHECK(call.r3 == s.motion && call.r27 == g.proxy && call.r28 == s.body && call.r29 == s.body + kEntityMotion);
  CHECK(g.Load(s.body + kEntityMotion) == s.motion);
  CHECK(g.Load(s.motion) == s.debris && g.Load(s.debris + kApplyPointImpulseSlot) == kDefaultRestitution);
  CHECK(PoolAllocate(kRigidBodyBytes) == s.body && PoolAllocate(kMotionBytes) == s.motion);
}

void TestDestroyInContactPointAddedLeavesTheBodyInTheManifold() {
  std::printf("destroying the body inside contactPointAdded leaves it in the manifold; the next step crashes alike\n");
  Reset();
  const uint32_t body = CreateBody(1.0f);
  const uint32_t debris = CreateBody(2.0f);
  const uint32_t listeners = g.Load(body + kEntityListeners);
  Destroy(nullptr, debris);
  g.on_contact_added = [](PPCContext& ctx, uint32_t entity) { Destroy(&ctx, entity); };
  const Contact contact[] = {On(body)};
  UpdateManifold(contact);
  CHECK(!g.IsLive(body));
  CHECK(g.events == std::vector<char>{'A'});
  CHECK(ManifoldCount() == 1 && EntityOfPoint(ManifoldPoint(0)) == body);
  CHECK(BodyCount() == 1 && Body(0) == body);
  bool listeners_freed = false;
  for (const uint32_t freed : g.thread_freed) listeners_freed |= freed == listeners;
  CHECK(listeners_freed && g.Load(listeners) == g.proxy + kProxyEntityListener);

  g.on_contact_added = nullptr;
  SurfaceStep(kStep60);
  CHECK(g.invalid.size() == 1);
  if (g.invalid.size() != 1) return;
  CHECK(g.invalid[0].target == kDefaultRestitution && g.invalid[0].lr == kImpulseCallSite);
  CHECK(g.invalid[0].r28 == body);
}

// Havok's contract for removals from inside the simulation: lock critical operations, and hkWorld::removeEntity
// queues the removal with a reference until the lock drops.
void TestLockedWorldDefersRemovalInBothWindows() {
  std::printf("with critical operations locked both windows queue the removal and the body dies after the flush\n");
  Reset();
  uint32_t body = CreateBody(1.0f);
  const Contact contact[] = {On(body)};
  UpdateManifold(contact);
  g.on_object_interaction = [](PPCContext& ctx, uint32_t entity) { Destroy(&ctx, entity); };
  LockCriticalOperations();
  SurfaceStep(kStep60);
  CHECK(g.IsLive(body) && g.Load16(body + kRefCount) == 2);
  CHECK(g.Load(g.queue + kArraySize) == 1 && g.Load(g.world + kWorldPendingOperations) == 1);
  CHECK(g.impulses.size() == 1 && g.invalid.empty());
  UnlockAndFlush();
  CHECK(!g.IsLive(body) && ManifoldCount() == 0 && BodyCount() == 0);

  Reset();
  body = CreateBody(1.0f);
  const Contact again[] = {On(body)};
  g.on_contact_added = [](PPCContext& ctx, uint32_t entity) { Destroy(&ctx, entity); };
  LockCriticalOperations();
  UpdateManifold(again);
  CHECK(g.IsLive(body) && ManifoldCount() == 1);
  UnlockAndFlush();
  CHECK(!g.IsLive(body) && ManifoldCount() == 0 && BodyCount() == 0);
  SurfaceStep(kStep60);
  CHECK(g.invalid.empty() && g.impulses.empty());
}

enum class Action : uint8_t { kNone, kRemove, kDestroy, kListenerOff, kListenerOn };
constexpr const char* kActionNames[] = {"-", "remove", "destroy", "listener-off", "listener-on"};

struct Held {
  uint32_t entity;
  bool in_world;
  float angle;
};

struct Rng {
  uint64_t state;
  uint32_t Next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return uint32_t(state >> 32);
  }
  uint32_t Below(uint32_t n) { return Next() % n; }
};

struct StressRun {
  std::vector<Held> held;
  std::string log;
  bool callback_removal = false;
  uint32_t created = 0;
};

StressRun* g_run = nullptr;

Held* FindHeld(uint32_t entity) {
  for (Held& h : g_run->held) {
    if (h.entity == entity) return &h;
  }
  return nullptr;
}

void ToggleListener(bool on) {
  const uint32_t data = g.Load(g.proxy + kProxyListeners);
  const uint32_t count = g.Load(g.proxy + kProxyListeners + kArraySize);
  if (on && count == 0) {
    g.Store(data, g.listener);
    g.Store(g.proxy + kProxyListeners + kArraySize, 1);
  } else if (!on && count == 1) {
    g.Store(g.proxy + kProxyListeners + kArraySize, 0);
  }
}

// What the game may do with a body it holds; inside a callback when `ctx` is the listener call.
void Apply(const PPCContext* ctx, uint32_t entity, Action action) {
  Held* held = FindHeld(entity);
  switch (action) {
    case Action::kNone:
      return;
    case Action::kListenerOff:
    case Action::kListenerOn:
      ToggleListener(action == Action::kListenerOn);
      return;
    case Action::kRemove:
      if (!held || !held->in_world) return;
      held->in_world = false;
      Remove(ctx, entity);
      break;
    case Action::kDestroy: {
      if (!held) return;
      const bool in_world = held->in_world;
      g_run->held.erase(g_run->held.begin() + (held - g_run->held.data()));
      if (in_world) Remove(ctx, entity);
      Release(ctx, entity);
      break;
    }
  }
  if (ctx) g_run->callback_removal = true;
}

Action PickAction(Rng& rng) {
  const uint32_t roll = rng.Below(10);
  if (roll < 5) return Action::kNone;
  if (roll < 7) return Action::kDestroy;
  if (roll < 8) return Action::kRemove;
  return roll < 9 ? Action::kListenerOff : Action::kListenerOn;
}

bool StaleReference() {
  for (uint32_t i = 0; i < ManifoldCount(); ++i) {
    const uint32_t entity = EntityOfPoint(ManifoldPoint(i));
    if (entity && !g.IsLive(entity)) return true;
  }
  for (uint32_t i = 0; i < BodyCount(); ++i) {
    if (!g.IsLive(Body(i))) return true;
  }
  return false;
}

struct StressResult {
  int failed_seeds = 0;
  int failed_without_callback_removal = 0;
  int restitution_calls = 0;
  int null_calls = 0;
  int other_calls = 0;
  uint32_t other_target = 0;
  int calls_off_site = 0;
  uint32_t first_seed = 0;
  std::string first_log;
};

constexpr int kStressSteps = 120;
constexpr uint32_t kStressSeeds = 48;

// One seeded run: bodies created, touched, pushed, removed and destroyed outside and inside the proxy's callbacks,
// steps alternating 1/60 and 1/30 s. `locked` runs the proxy's update and step with critical operations locked.
// Stops at the first stale body or invalid call; a stale body gets one more plain step to show what it calls.
void StressSeed(uint32_t seed, bool locked, StressResult& result, bool verbose) {
  StressRun run;
  g_run = &run;
  Reset();
  Rng rng{0x9E3779B97F4A7C15ull ^ (uint64_t(seed) << 17 | seed)};
  char line[96];
  for (int step = 0; step < kStressSteps; ++step) {
    const size_t calls_before = g.invalid.size();
    const uint32_t op = rng.Below(10);
    if (op < 2) {
      if (run.held.size() >= 5) continue;
      const float angle = 36.0f * float(run.created++ % 5);
      run.held.push_back({CreateBody(float(run.created)), true, angle});
      std::snprintf(line, sizeof(line), "create");
    } else if (op < 4) {
      if (run.held.empty()) continue;
      const uint32_t entity = run.held[rng.Below(uint32_t(run.held.size()))].entity;
      const Action action = op == 2 ? Action::kDestroy : Action::kRemove;
      Apply(nullptr, entity, action);
      std::snprintf(line, sizeof(line), "%s", kActionNames[int(action)]);
    } else if (op < 6) {
      std::vector<Contact> contacts;
      for (const Held& h : run.held) {
        if (h.in_world && rng.Below(2) == 0) contacts.push_back({h.entity + kEntityCollidable, h.angle});
      }
      const Action action = PickAction(rng);
      g.on_contact_added = [action](PPCContext& ctx, uint32_t entity) { Apply(&ctx, entity, action); };
      if (locked) LockCriticalOperations();
      UpdateManifold(contacts);
      if (locked) UnlockAndFlush();
      g.on_contact_added = nullptr;
      std::snprintf(line, sizeof(line), "update(%zu,added:%s)", contacts.size(), kActionNames[int(action)]);
    } else if (op < 9) {
      const Action object = PickAction(rng);
      g.on_object_interaction = [object](PPCContext& ctx, uint32_t entity) { Apply(&ctx, entity, object); };
      const bool sixty = step % 2 == 0;
      if (locked) LockCriticalOperations();
      SurfaceStep(sixty ? kStep60 : kStep30);
      if (locked) UnlockAndFlush();
      g.on_object_interaction = nullptr;
      std::snprintf(line, sizeof(line), "step%d(object:%s)", sixty ? 60 : 30, kActionNames[int(object)]);
    } else {
      const bool on = rng.Below(2) == 0;
      ToggleListener(on);
      std::snprintf(line, sizeof(line), "%s", on ? "listener-on" : "listener-off");
    }
    run.log += line;
    run.log += ' ';
    if (verbose) std::printf("  %s\n", line);
    const bool stale = StaleReference();
    if (stale && g.invalid.size() == calls_before) {
      SurfaceStep(kStep60);
      run.log += "step60(plain) ";
      if (verbose) std::printf("  step60(plain)\n");
    }
    if (!stale && g.invalid.size() == calls_before) continue;
    for (size_t i = calls_before; i < g.invalid.size(); ++i) {
      if (g.invalid[i].lr != kImpulseCallSite) ++result.calls_off_site;
      if (g.invalid[i].target == kDefaultRestitution) {
        ++result.restitution_calls;
      } else if (g.invalid[i].target == 0) {
        ++result.null_calls;
      } else {
        ++result.other_calls;
        result.other_target = g.invalid[i].target;
      }
      if (verbose) std::printf("  invalid call 0x%08X at lr 0x%08X\n", g.invalid[i].target, g.invalid[i].lr);
    }
    if (result.failed_seeds++ == 0) {
      result.first_seed = seed;
      result.first_log = run.log;
    }
    if (!run.callback_removal) ++result.failed_without_callback_removal;
    break;
  }
  g_run = nullptr;
}

void TestSeededLifecycleStress() {
  std::printf("seeded lifecycle stress: only removals inside the proxy's callbacks break it; locking fixes them all\n");
  StressResult unlocked;
  StressResult locked;
  for (uint32_t seed = 1; seed <= kStressSeeds; ++seed) {
    StressSeed(seed, false, unlocked, false);
    StressSeed(seed, true, locked, false);
  }
  std::printf("  unlocked: %d of %u seeds broke; invalid calls of 0x3ECCCCCD: %d, of 0: %d, other: %d (last 0x%08X)\n",
              unlocked.failed_seeds, kStressSeeds, unlocked.restitution_calls, unlocked.null_calls,
              unlocked.other_calls, unlocked.other_target);
  if (unlocked.failed_seeds > 0) {
    std::printf("  first: seed %u (--replay %u): %s\n", unlocked.first_seed, unlocked.first_seed,
                unlocked.first_log.c_str());
  }
  std::printf("  locked: %d of %u seeds broke\n", locked.failed_seeds, kStressSeeds);
  if (locked.failed_seeds > 0) std::printf("  locked first: seed %u: %s\n", locked.first_seed, locked.first_log.c_str());
  CHECK(unlocked.failed_seeds > 0);
  CHECK(unlocked.restitution_calls > 0);
  CHECK(unlocked.failed_without_callback_removal == 0);
  CHECK(unlocked.calls_off_site == 0);
  CHECK(locked.failed_seeds == 0);
}

// The crash reporter end to end: a child process makes the same invalid call and aborts the way the SDK's
// InvalidFunctionTrap does, with the report, a guest context provider and the function resolver installed.
constexpr const char* kExpectedRevision = CRACKDOWN_CODE_REVISION;
constexpr const char* kExpectedFingerprint = CRACKDOWN_RUNTIME_FINGERPRINT;

PPCContext* g_live = nullptr;

uint32_t ChildFunctionAt(uint64_t host) {
#ifdef _WIN32
  static const PPCFuncMapping kChildMappings[] = {{kSurfaceInteractionsAddress, surface_interactions}, {0, nullptr}};
  DWORD64 image = 0;
  const PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(host, &image, nullptr);
  return entry ? crackdown::GuestFunctionStartingAt(kChildMappings, image + entry->BeginAddress) : 0;
#else
  (void)host;
  return 0;
#endif
}

bool ChildGuestContext(uint64_t host_rip, uint64_t, crackdown::CrashGuestContext* out) {
  if (!g_live || !out) return false;
  *out = crackdown::CrashGuestContext{};
  out->valid = true;
  out->guest_thread_id = kChildGuestThread;
  out->guest_function_address = host_rip ? ChildFunctionAt(host_rip) : 0;
  crackdown::FillGuestCrashRegisters(*g_live, out);
  return true;
}

[[noreturn]] void TrapLikeTheSdk(PPCContext& ctx, uint32_t target) {
  ctx.last_indirect_target = target;
  g_live = &ctx;
  std::fprintf(stderr, "Call to invalid or unregistered function at guest address 0x%08X\n", target);
  std::abort();
}

#ifdef _WIN32
std::string g_child_log;

// Stands in for the runtime's own SIGABRT handler, which must still run after the block.
void EarlierAbortHandler(int) {
  std::ofstream out(g_child_log, std::ios::binary | std::ios::app);
  out << "earlier abort handler ran\n";
}
#endif

int RunInvalidCallChild(const std::string& log) {
#ifdef _WIN32
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
  if (!g.base) g.base = ReserveGuestMemory();
  if (!g.base) return 2;
  crackdown::InstallCrashReporting(log.c_str());
#ifdef _WIN32
  g_child_log = log;
  std::signal(SIGABRT, &EarlierAbortHandler);
  crackdown::InstallRuntimeAbortReport();
#endif
  crackdown::SetCrashGuestContextProvider(&ChildGuestContext);
  crackdown::SetCrashGuestFunctionResolver(&ChildFunctionAt);
  DestroyedBodyScene();
  g.on_invalid = [](PPCContext& ctx, uint32_t target) { TrapLikeTheSdk(ctx, target); };
  SurfaceStep(kStep60);
  return 4;
}

void CheckChildReport(const std::string& text, const IndirectCall& expected) {
  CHECK(CountOf(text, "CRASH REPORT") == 1);
  CHECK(Has(text, "Runtime abort (SIGABRT)"));
  CHECK(Has(text, "Exception code: 0x40000015"));
  CHECK(Has(text, "Guest PowerPC context: thread=" + Hex8(kChildGuestThread) + " last_indirect=0x3ECCCCCD call_site=" +
                      Hex8(kCallSite) + "\n"));
  CHECK(Has(text, " lr=" + Hex8(expected.lr) + " ctr=0x3ECCCCCD "));
  CHECK(Has(text, " r27=" + Hex8(expected.r27) + " r28=" + Hex8(expected.r28) + " r29=" + Hex8(expected.r29) + " "));
  CHECK(Has(text, std::string("Code revision: ") + kExpectedRevision));
  CHECK(Has(text, std::string("Runtime fingerprint: ") + kExpectedFingerprint));
}

#ifdef _WIN32
std::wstring SelfPath() {
  wchar_t path[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  return path;
}

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string utf8(size_t(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, utf8.data(), length, nullptr, nullptr);
  utf8.resize(size_t(length) - 1);
  return utf8;
}

DWORD RunChild(const std::wstring& arguments, const std::filesystem::path& working_dir) {
  crackdown::test_isolation::ClearSessionLogEnvironment();
  std::wstring command = L"\"" + SelfPath() + L"\" " + arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      working_dir.c_str(), &startup, &process)) {
    std::printf("  FAIL could not start child (%lu)\n", GetLastError());
    return 0xFFFFFFFFu;
  }
  DWORD exit_code = 0xFFFFFFFFu;
  if (WaitForSingleObject(process.hProcess, 30000) == WAIT_TIMEOUT) {
    TerminateProcess(process.hProcess, exit_code);
    std::printf("  FAIL the child did not exit\n");
  } else {
    GetExitCodeProcess(process.hProcess, &exit_code);
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return exit_code;
}
#endif

void TestInvalidCallChildWritesTheReport() {
  std::printf("a child making the same invalid call writes the abort report with the guest call site\n");
  DestroyedBodyScene();
  SurfaceStep(kStep60);
  CHECK(g.invalid.size() == 1);
  if (g.invalid.size() != 1) return;
  const IndirectCall expected = g.invalid[0];
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("crackdown_character_proxy_child",
                                                                crackdown::test_isolation::RepoRootFromSrcDir());
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path log = iso.ChildPath("crackdown_031.log");
  check::WriteText(log, "run started\n");
#ifdef _WIN32
  CHECK(RunChild(L"--child invalid-call \"" + log.wstring() + L"\"", iso.path()) == 3u);
  const std::string text = check::ReadText(log);
  CheckChildReport(text, expected);
  CHECK(Has(text, " guest=" + Hex8(kSurfaceInteractionsAddress) + "\n"));
  CHECK(crackdown::ValidateMinidumpHeader(iso.ChildPath("crackdown_031.dmp")));
  CHECK(Has(text, "Minidump: crackdown_031.dmp"));
  const size_t block = text.find("CRASH REPORT");
  const size_t earlier = text.find("earlier abort handler ran");
  CHECK(block != std::string::npos && earlier != std::string::npos && earlier > block);
#else
  std::fflush(stdout);
  const pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) _exit(RunInvalidCallChild(log.string()));
  int status = 0;
  pid_t done = 0;
  for (int ms = 0; ms < 30000 && done == 0; ms += 10) {
    done = waitpid(pid, &status, WNOHANG);
    if (done == 0) usleep(10000);
  }
  if (done == 0) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(done == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
  CheckChildReport(check::ReadText(log), expected);
#endif
  CHECK(check::ReadText(log).starts_with("run started\n"));
  CHECK(iso.SafeCleanup());
}

int Replay(uint32_t seed) {
  StressResult result;
  std::printf("replaying seed %u without the lock\n", seed);
  StressSeed(seed, false, result, true);
  std::printf("%s\n", result.failed_seeds ? "the seed broke" : "the seed ran clean");
  return 0;
}

}  // namespace

void GuestIndirectCall(PPCContext& ctx, u8*, u32 target) { Dispatch(ctx, target); }

void GuestUnexpected(const char* symbol) {
  std::printf("unexpected guest call %s\n", symbol);
  std::exit(1);
}

// Simulated hkWorld island activation: records which island the real activate asked for.
REX_EXTERN(world_activate) { g.activated.push_back(ctx.r4.u32); }
REX_EXTERN(inertia_world) { GuestUnexpected("inertia_world"); }
REX_EXTERN(thread_free) { g.thread_freed.push_back(ctx.r4.u32); }
REX_EXTERN(pool_lock) {}
REX_EXTERN(leave_critical_section) {}
REX_EXTERN(init_critical_section) { ctx.r3.u64 = 1; }
REX_EXTERN(copy_memory) { std::memmove(g.At(ctx.r3.u32), g.At(ctx.r4.u32), ctx.r5.u32); }

// Simulated hkArray growth: new storage from the test heap, flagged so no destructor hands it to thread memory.
REX_EXTERN(array_reserve) {
  const uint32_t header = ctx.r3.u32;
  const uint32_t element = ctx.r4.u32;
  const uint32_t capacity = g.Load(header + kArrayCapacity) & 0x3FFFFFFFu;
  const uint32_t grown = capacity ? capacity * 2 : 4;
  const uint32_t data = g.Bump(grown * element);
  std::memcpy(g.At(data), g.At(g.Load(header + kArrayData)), g.Load(header + kArraySize) * element);
  g.Store(header + kArrayData, data);
  g.Store(header + kArrayCapacity, kDontDeallocate | grown);
}

int main(int argc, char** argv) {
#ifdef _WIN32
  int wide_count = 0;
  wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &wide_count);
  if (wide && wide_count >= 4 && std::wstring(wide[1]) == L"--child" && std::wstring(wide[2]) == L"invalid-call") {
    return RunInvalidCallChild(Utf8(wide[3]));
  }
  if (wide) LocalFree(wide);
#endif
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  if (argc >= 3 && std::string(argv[1]) == "--replay") return Replay(uint32_t(std::strtoul(argv[2], nullptr, 10)));
  TestNewContactIsRegisteredAndPushed();
  TestFixedBodyAndCharacterPhantomGetNoImpulse();
  TestRemovalInObjectInteractionKeepsTheBody();
  TestDestroyInObjectInteractionCallsTheRestitution();
  TestDestroyInContactPointAddedLeavesTheBodyInTheManifold();
  TestLockedWorldDefersRemovalInBothWindows();
  TestSeededLifecycleStress();
  TestInvalidCallChildWritesTheReport();
  return check::Finish(kTitleUpdate6 ? "character_proxy_guest_tu6_tests" : "character_proxy_guest_base_tests");
}
