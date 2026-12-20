#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <sys/uio.h>
#include <unistd.h>

// Runs inside a signal handler: system calls and static memory only. dladdr and backtrace take the loader lock, which the
// crashed thread may hold, and an unwinder stops at a jump into data.
namespace crackdown::crash_native {

// Copies memory that may be unmapped; false instead of a second fault.
inline bool ReadMemory(uint64_t address, void* out, size_t size) {
  iovec local{out, size};
  iovec remote{reinterpret_cast<void*>(address), size};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(size);
}

struct Mapping {
  uint64_t start = 0;
  uint64_t end = 0;
  uint64_t offset = 0;
  uint64_t inode = 0;
  uint64_t device = 0;
  char permissions[5] = {};
  char name[64] = {};

  bool known() const { return end != 0; }
  bool executable() const { return permissions[2] == 'x'; }
  bool Contains(uint64_t address) const { return address >= start && address < end; }
};

inline const char* ParseHex(const char* at, uint64_t& value) {
  value = 0;
  for (;; ++at) {
    const char c = *at;
    const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (digit < 0) {
      return at;
    }
    value = value * 16 + uint64_t(digit);
  }
}

// One /proc/self/maps row: "start-end perms offset major:minor inode   path". Keeps the file name only.
inline bool ParseMapping(const char* row, Mapping& out) {
  out = Mapping{};
  const char* at = ParseHex(row, out.start);
  if (*at != '-') {
    return false;
  }
  at = ParseHex(at + 1, out.end);
  if (*at != ' ') {
    return false;
  }
  ++at;
  for (int i = 0; i < 4; ++i, ++at) {
    if (*at == '\0') {
      return false;
    }
    out.permissions[i] = *at;
  }
  uint64_t major = 0;
  uint64_t minor = 0;
  at = ParseHex(*at == ' ' ? at + 1 : at, out.offset);
  at = ParseHex(*at == ' ' ? at + 1 : at, major);
  at = ParseHex(*at == ':' ? at + 1 : at, minor);
  out.device = (major << 32) | minor;
  while (*at == ' ') {
    ++at;
  }
  for (; *at >= '0' && *at <= '9'; ++at) {
    out.inode = out.inode * 10 + uint64_t(*at - '0');
  }
  while (*at == ' ') {
    ++at;
  }
  const char* name = at;
  for (const char* c = at; *c != '\0'; ++c) {
    if (*c == '/') {
      name = c + 1;
    }
  }
  size_t length = 0;
  for (; name[length] != '\0' && length + 1 < sizeof(out.name); ++length) {
    out.name[length] = name[length];
  }
  out.name[length] = '\0';
  return out.end > out.start;
}

class ProcessMap {
 public:
  static constexpr size_t kMaxMappings = 4096;

  // `queries` receive the mapping that holds each address, whatever it is; the table keeps modules and code only.
  void Load(const uint64_t* addresses, Mapping* queries, size_t query_count) {
    count_ = 0;
    const int file = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (file < 0) {
      return;
    }
    size_t length = 0;
    bool overlong = false;
    for (;;) {
      const ssize_t got = read(file, chunk_, sizeof(chunk_));
      if (got <= 0) {
        break;
      }
      for (ssize_t i = 0; i < got; ++i) {
        if (chunk_[i] != '\n') {
          if (length + 1 < sizeof(row_)) {
            row_[length++] = chunk_[i];
          } else {
            overlong = true;
          }
          continue;
        }
        row_[length] = '\0';
        Mapping mapping;
        if (!overlong && ParseMapping(row_, mapping)) {
          Keep(mapping, addresses, queries, query_count);
        }
        length = 0;
        overlong = false;
      }
    }
    close(file);
  }

  const Mapping* Find(uint64_t address) const {
    size_t low = 0;
    size_t high = count_;
    while (low < high) {
      const size_t middle = low + (high - low) / 2;
      if (address >= mappings_[middle].end) {
        low = middle + 1;
      } else {
        high = middle;
      }
    }
    return low < count_ && mappings_[low].Contains(address) ? &mappings_[low] : nullptr;
  }

  const Mapping* FindByName(const char* prefix) const {
    const size_t length = std::strlen(prefix);
    for (size_t i = 0; i < count_; ++i) {
      if (std::strncmp(mappings_[i].name, prefix, length) == 0) {
        return &mappings_[i];
      }
    }
    return nullptr;
  }

  // Where the file starts in memory, so that an address minus it is the address symbol tools take.
  uint64_t BaseOf(const Mapping& mapping) const {
    for (size_t i = size_t(&mapping - mappings_) + 1; i > 0; --i) {
      const Mapping& candidate = mappings_[i - 1];
      if (candidate.inode == mapping.inode && candidate.device == mapping.device && candidate.offset == 0) {
        return candidate.start;
      }
    }
    return mapping.start - mapping.offset;
  }

 private:
  void Keep(const Mapping& mapping, const uint64_t* addresses, Mapping* queries, size_t query_count) {
    for (size_t i = 0; i < query_count; ++i) {
      if (mapping.Contains(addresses[i])) {
        queries[i] = mapping;
      }
    }
    if ((mapping.inode != 0 || mapping.executable()) && count_ < kMaxMappings) {
      mappings_[count_++] = mapping;
    }
  }

  Mapping mappings_[kMaxMappings] = {};
  size_t count_ = 0;
  char chunk_[4096] = {};
  char row_[4352] = {};
};

// The GNU build ID of the ELF image at `base` as lower-case hex; false when there is none.
inline bool ReadBuildId(uint64_t base, char* out, size_t size) {
  ElfW(Ehdr) header;
  if (!ReadMemory(base, &header, sizeof(header)) || std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 ||
      header.e_phentsize != sizeof(ElfW(Phdr))) {
    return false;
  }
  for (int i = 0; i < header.e_phnum && i < 64; ++i) {
    ElfW(Phdr) segment;
    if (!ReadMemory(base + header.e_phoff + size_t(i) * sizeof(segment), &segment, sizeof(segment))) {
      return false;
    }
    if (segment.p_type != PT_NOTE) {
      continue;
    }
    const uint64_t notes = header.e_type == ET_EXEC ? segment.p_vaddr : base + segment.p_vaddr;
    for (uint64_t at = 0; at + sizeof(ElfW(Nhdr)) <= segment.p_memsz;) {
      ElfW(Nhdr) note;
      if (!ReadMemory(notes + at, &note, sizeof(note))) {
        break;
      }
      const uint64_t name = at + sizeof(note);
      const uint64_t description = name + ((uint64_t(note.n_namesz) + 3) & ~uint64_t(3));
      uint8_t id[32];
      char owner[4];
      if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && note.n_descsz > 0 && note.n_descsz <= sizeof(id) &&
          size > note.n_descsz * 2 && ReadMemory(notes + name, owner, 4) && std::memcmp(owner, "GNU", 4) == 0 &&
          ReadMemory(notes + description, id, note.n_descsz)) {
        for (uint32_t byte = 0; byte < note.n_descsz; ++byte) {
          out[byte * 2] = "0123456789abcdef"[id[byte] >> 4];
          out[byte * 2 + 1] = "0123456789abcdef"[id[byte] & 0xF];
        }
        out[note.n_descsz * 2] = '\0';
        return true;
      }
      at = description + ((uint64_t(note.n_descsz) + 3) & ~uint64_t(3));
    }
  }
  return false;
}

#if defined(__x86_64__)
// True when the instruction before `address` is a call, so a stack word holding it can be a return address.
inline bool FollowsCall(uint64_t address) {
  uint8_t code[7];
  if (address < sizeof(code) || !ReadMemory(address - sizeof(code), code, sizeof(code))) {
    return false;
  }
  if (code[2] == 0xE8) {
    return true;
  }
  for (size_t length = 2; length <= sizeof(code); ++length) {
    const uint8_t* at = code + sizeof(code) - length;
    if (at[0] != 0xFF || ((at[1] >> 3) & 7) != 2) {
      continue;
    }
    const int mode = at[1] >> 6;
    const int base = at[1] & 7;
    size_t size = 2;
    if (mode != 3 && base == 4) {
      size += 1;
      if (mode == 0 && length > 2 && (at[2] & 7) == 5) {
        size += 4;
      }
    }
    size += mode == 1 ? 1 : mode == 2 || (mode == 0 && base == 5) ? 4 : 0;
    if (size == length) {
      return true;
    }
  }
  return false;
}

// Return addresses found on the stack, nearest first. Stale ones can appear among them.
inline size_t ScanStack(const ProcessMap& map, uint64_t stack_pointer, uint64_t* out, size_t capacity) {
  constexpr size_t kMaxWords = 2048;
  size_t found = 0;
  uint64_t at = stack_pointer & ~uint64_t(7);
  for (size_t word = 0; word < kMaxWords && found < capacity; ++word, at += 8) {
    uint64_t value = 0;
    if (!ReadMemory(at, &value, sizeof(value))) {
      break;
    }
    const Mapping* mapping = map.Find(value);
    if (mapping != nullptr && mapping->executable() && FollowsCall(value)) {
      out[found++] = value;
    }
  }
  return found;
}
#endif

}  // namespace crackdown::crash_native
