#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace crackdown::test_isolation {

inline constexpr int kBlockedExitCode = 78;

inline std::string NormalizeForPrefixCompare(const std::filesystem::path& p) {
  const std::u8string u8 = p.lexically_normal().generic_u8string();
  std::string s(u8.begin(), u8.end());
  while (s.size() > 1 && s.back() == '/') {
#if defined(_WIN32)
    if (s.size() == 3 && s[1] == ':') {
      break;
    }
#endif
    s.pop_back();
  }
#if defined(_WIN32)
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
  return s;
}

inline bool IsSameOrChildPath(const std::filesystem::path& candidate,
                              const std::filesystem::path& parent) {
  if (candidate.empty() || parent.empty()) {
    return false;
  }
  const std::string c = NormalizeForPrefixCompare(candidate);
  const std::string p = NormalizeForPrefixCompare(parent);
  if (c == p) {
    return true;
  }
  if (c.size() > p.size() && c.compare(0, p.size(), p) == 0) {
    return p.back() == '/' || c[p.size()] == '/';
  }
  return false;
}

inline bool HasForbiddenSegment(const std::filesystem::path& p) {
  for (const auto& part : p) {
    const std::string s = NormalizeForPrefixCompare(part);
    if (s == "." || s == ".." || s == ".git" || s == ".claude") {
      return true;
    }
  }
  return false;
}

inline bool IsLinkOrReparse(const std::filesystem::path& p) {
  std::error_code ec;
  const auto st = std::filesystem::symlink_status(p, ec);
  if (ec || std::filesystem::is_symlink(st)) {
    return true;
  }
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesW(p.c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    WIN32_FIND_DATAW data{};
    HANDLE h = FindFirstFileW(p.c_str(), &data);
    if (h != INVALID_HANDLE_VALUE) {
      FindClose(h);
      return data.dwReserved0 == IO_REPARSE_TAG_SYMLINK ||
             data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
    }
    return true;
  }
#endif
  return false;
}

struct RootValidation {
  bool ok = false;
  bool canonical_failed = false;
  std::filesystem::path verified_path;
  std::string reason;
};

// Validates that `candidate` is a nonempty absolute path strictly outside `repo_root` and its
// ancestors, with no forbidden segments or symlinks/junctions. When `require_canonical` is true,
// std::filesystem::canonical() must succeed and the canonical path is re-validated.
inline RootValidation ValidateIsolatedTestRoot(const std::filesystem::path& candidate,
                                               const std::filesystem::path& repo_root,
                                               bool require_canonical) {
  RootValidation r{};
  if (candidate.empty()) {
    r.reason = "empty temporary root";
    return r;
  }
  if (!candidate.is_absolute()) {
    r.reason = "relative temporary root";
    return r;
  }
  if (HasForbiddenSegment(candidate)) {
    r.reason = "forbidden path segment (., .., .git, or .claude)";
    return r;
  }
  if (candidate == candidate.root_path()) {
    r.reason = "filesystem root rejected";
    return r;
  }
  if (!repo_root.empty()) {
    if (IsSameOrChildPath(candidate, repo_root)) {
      r.reason = "path is inside repository root";
      return r;
    }
    if (IsSameOrChildPath(repo_root, candidate)) {
      r.reason = "path is an ancestor of repository root";
      return r;
    }
  }

  std::error_code ec;
  if (std::filesystem::exists(candidate, ec)) {
    if (IsLinkOrReparse(candidate)) {
      r.reason = "symlink or junction rejected";
      return r;
    }
    if (!std::filesystem::is_directory(candidate, ec) || ec) {
      r.reason = "target is not a directory";
      return r;
    }
    if (std::filesystem::exists(candidate / ".git", ec) ||
        std::filesystem::exists(candidate / ".claude", ec)) {
      r.reason = "directory contains .git or .claude";
      return r;
    }
  }

  if (require_canonical) {
    std::error_code canon_ec;
    const auto canon = std::filesystem::canonical(candidate, canon_ec);
    if (canon_ec || canon.empty()) {
      r.canonical_failed = true;
      r.reason = "std::filesystem::canonical failed: " +
                 (canon_ec ? canon_ec.message() : std::string("empty canonical path"));
      return r;
    }
    if (HasForbiddenSegment(canon) || canon == canon.root_path() || IsLinkOrReparse(canon)) {
      r.reason = "canonical path failed safety checks";
      return r;
    }
    if (!repo_root.empty()) {
      std::error_code repo_ec;
      const auto canon_repo = std::filesystem::canonical(repo_root, repo_ec);
      if (repo_ec || canon_repo.empty()) {
        r.canonical_failed = true;
        r.reason = "could not resolve repository root";
        return r;
      }
      if (IsSameOrChildPath(canon, canon_repo) || IsSameOrChildPath(canon_repo, canon)) {
        r.reason = "canonical path overlaps repository";
        return r;
      }
    }
    r.verified_path = canon;
    r.ok = true;
    return r;
  }

  r.verified_path = candidate;
  r.ok = true;
  return r;
}

inline std::filesystem::path RepoRootFromSrcDir() {
#if defined(CRACKDOWN_SRC_DIR)
  return std::filesystem::path(CRACKDOWN_SRC_DIR).parent_path();
#else
  return {};
#endif
}

inline void ClearSessionLogEnvironment() {
#if defined(_WIN32)
  SetEnvironmentVariableW(L"CRACKDOWN_SESSION_LOG", nullptr);
  SetEnvironmentVariableW(L"CRACKDOWN_SESSION_PARENT", nullptr);
  SetEnvironmentVariableW(L"CRACKDOWN_SESSION_ID", nullptr);
  SetEnvironmentVariableW(L"CRACKDOWN_PARENT_SESSION_ID", nullptr);
#else
  unsetenv("CRACKDOWN_SESSION_LOG");
  unsetenv("CRACKDOWN_SESSION_PARENT");
  unsetenv("CRACKDOWN_SESSION_ID");
  unsetenv("CRACKDOWN_PARENT_SESSION_ID");
#endif
}

class IsolatedTempDir {
 public:
  bool ok() const noexcept { return ok_; }
  bool canonical_failed() const noexcept { return canonical_failed_; }
  const std::filesystem::path& path() const noexcept { return root_; }
  const std::string& error() const noexcept { return error_; }

  std::filesystem::path ChildPath(const std::filesystem::path& relative) const {
    if (!ok_ || root_.empty() || relative.empty() || relative.is_absolute() ||
        HasForbiddenSegment(relative)) {
      return {};
    }
    const std::filesystem::path full = root_ / relative;
    if (!IsSameOrChildPath(full, root_)) {
      return {};
    }
    return full;
  }

  bool SafeCleanup(const std::filesystem::path& repo_root = RepoRootFromSrcDir()) {
    if (!ok_ || root_.empty()) {
      return false;
    }
    const auto check = ValidateIsolatedTestRoot(root_, repo_root.empty() ? repo_root_ : repo_root, true);
    if (!check.ok || NormalizeForPrefixCompare(check.verified_path) != NormalizeForPrefixCompare(root_) ||
        NormalizeForPrefixCompare(check.verified_path.parent_path()) != NormalizeForPrefixCompare(parent_)) {
      return false;
    }
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(check.verified_path, ec), end;
         !ec && it != end; it.increment(ec)) {
      const auto& child = it->path();
      if (HasForbiddenSegment(child) || IsLinkOrReparse(child)) return false;
      const auto resolved = std::filesystem::canonical(child, ec);
      if (ec || !IsSameOrChildPath(resolved, check.verified_path)) return false;
    }
    if (ec) return false;
    std::filesystem::remove_all(check.verified_path, ec);
    ok_ = false;
    return !ec;
  }

  static IsolatedTempDir Create(std::string_view tag,
                                const std::filesystem::path& repo_root = RepoRootFromSrcDir(),
                                const std::filesystem::path& base_override = {}) {
    IsolatedTempDir out;
    std::error_code ec;
    const std::filesystem::path base =
        base_override.empty() ? std::filesystem::temp_directory_path(ec) : base_override;
    if (ec || base.empty()) {
      out.error_ = "temp_directory_path unavailable";
      return out;
    }
    const std::filesystem::path prefix(tag);
    if (repo_root.empty() || prefix.empty() || prefix.has_root_path() || prefix.has_parent_path() ||
        HasForbiddenSegment(prefix)) {
      out.error_ = "missing repository root or invalid temporary directory tag";
      return out;
    }
    const auto base_check = ValidateIsolatedTestRoot(base, repo_root, true);
    if (!base_check.ok) {
      out.canonical_failed_ = base_check.canonical_failed;
      out.error_ = "base temp directory unsafe: " + base_check.reason;
      return out;
    }

    static std::atomic<uint32_t> counter{0};
    const uint32_t seq = counter.fetch_add(1, std::memory_order_relaxed);
#if defined(_WIN32)
    const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    const auto tick = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFu);
    char suffix[64];
    std::snprintf(suffix, sizeof(suffix), "_p%lu_%u_%04llx", pid, static_cast<unsigned>(seq), tick);
    const std::filesystem::path candidate = base_check.verified_path / (std::string(tag) + suffix);

    if (!std::filesystem::create_directory(candidate, ec) || ec) {
      out.error_ = "failed to create isolated temp directory";
      return out;
    }

    const auto check = ValidateIsolatedTestRoot(candidate, repo_root, true);
    if (!check.ok || NormalizeForPrefixCompare(check.verified_path) != NormalizeForPrefixCompare(candidate)) {
      out.canonical_failed_ = check.canonical_failed;
      out.error_ = check.ok ? "temporary directory resolved outside its expected path" : check.reason;
      return out;
    }
    out.root_ = check.verified_path;
    out.parent_ = base_check.verified_path;
    out.repo_root_ = repo_root;
    out.ok_ = true;
    return out;
  }

 private:
  bool ok_ = false;
  bool canonical_failed_ = false;
  std::filesystem::path root_;
  std::filesystem::path parent_;
  std::filesystem::path repo_root_;
  std::string error_;
};

}  // namespace crackdown::test_isolation
