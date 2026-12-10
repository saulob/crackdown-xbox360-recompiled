#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>

namespace crackdown::online {

// Held for the life of the process by the first instance that uses a user folder. A second instance on the same
// folder gets none and plays online under a temporary identity instead of sharing the first one's.
enum class LockedOutChoice { kWait, kTemporaryIdentity };

// What a process does while another one holds the user folder's lock. The holder may be a launcher on its way out, so
// every process waits `wait_seconds` (`deadline` remembers when that ends). Then it plays under a temporary identity,
// except a named test instance, which keeps waiting: its identity and friends are the folder's, never a substitute's.
LockedOutChoice ChooseWhenLocked(bool named_instance, double now, double& deadline, double wait_seconds);

class InstanceLock {
 public:
  static std::unique_ptr<InstanceLock> TryAcquire(const std::filesystem::path& user_dir);
  ~InstanceLock();
  InstanceLock(const InstanceLock&) = delete;
  InstanceLock& operator=(const InstanceLock&) = delete;

 private:
  InstanceLock() = default;
  intptr_t handle_ = -1;
};

}  // namespace crackdown::online
