# Release security checks

Run these on the final artifacts, after the last package run. Repackaging changes the ZIP and AppImage hashes, so a scan
counts only for the exact file that gets published. No script uploads, publishes or tags anything.

A ZIP result does not cover the programs inside it, and a ZIP detection does not say which file caused it. Scan each file
on its own:

| File | Why |
| --- | --- |
| `Crackdown-v<version>-windows-x64.zip` | What Windows players download |
| `crackdown.exe`, from `dist\Crackdown-v<version>-windows-x64\` | The program Windows players run |
| `trg-updater.exe`, from the same folder | The helper that installs an update |
| `CrackdownRecompiled-v<version>-x86_64.AppImage` | What Linux players download |
| Every DLL, from the same folder | A ZIP result does not cover them |

`tools\package-release.ps1 -VerifyOnly dist\Crackdown-v<version>-windows-x64.zip` checks the ZIP without changing it: its name,
`.sha256`, structure and entries; the staging folder beside it, if there is one; the file list, build paths and token shapes;
and every program and DLL (ASLR, DEP, writable code, appended data, imports, version, and the runtime stamp of the DLLs of the
current version). Packaging runs the same checks.

## Recording the results

1. `tools\stamp-release-hashes.ps1` hashes the packages and every file inside the ZIP, compares each file with its source or
   the runtime stamp, and writes the Security table of the release notes, `dist\Crackdown-v<version>-virustotal.json` (the
   scans) and `dist\Crackdown-v<version>-release-audit.md` (the report: origin, version, signature, result and what is pending).
2. With a VirusTotal API key in the `VT_API_KEY` environment variable, `-Lookup` fills the results from the reports that
   already exist, one request every 16 seconds (the public API allows 4 a minute and 500 a day, and not for commercial use). It
   never uploads, and the key is not written anywhere. Without a key, search each SHA-256 by hand and set in the JSON
   `virustotal` to `https://www.virustotal.com/gui/file/<sha256>`, `detections` and `engines` to the two numbers of the score
   (`0/66`), `names` to the engines and detection names, and `analyzed` to the date. Upload by hand only a file it does not know.
3. Run `tools\stamp-release-hashes.ps1 -RequireScans`. It fails while a file does not match its source, or while a result is
   missing, incomplete, of another SHA-256, or has a detection without a `conclusion`. A rebuilt file starts as `pending` again.

`conclusion` holds how a detection was settled, such as the vendor's answer and its date. "Only one engine" is not a
conclusion.

## Before publishing

Do not publish while `-RequireScans` fails. Investigate a detection before anything else: compare with the previous
release, the pinned SDK and the build inputs. Send an unexplained one to the vendor (Microsoft:
https://www.microsoft.com/en-us/wdsi/filesubmission, as a software developer).

Never work around a detection by changing, packing or obfuscating a program for that purpose, by disabling a security
product or by asking players to add an exclusion.

## v1.1.0 investigation (2026-12-20)

VirusTotal, read by the maintainer:

| File | SHA-256 | Result |
| --- | --- | --- |
| `Crackdown-v1.1.0-windows-x64.zip` | `bd46f3bee0c33af88c690f2e260bf8245cf06b0156f511deba158c158a690fc7` | 0/63 (earlier analysis of the same file: 1/64, Microsoft Trojan:Script/Wacatac.B!ml) |
| `CrackdownRecompiled-v1.1.0-x86_64.AppImage` | `e4dbb4740fcbae1fe3a65c43d825f433e2fa523068492621b5875a1eb4413ff9` | 0/64 |
| `crackdown.exe` | `148e035a0614df62ed9f3cee0f7a69f263c5987ac786941b7a8bd4d474a16f10` | 0/66 |
| `trg-updater.exe` | `158d0249261d6f19ed7b91a4fb88d6caafbbd791ff33518da286eea5432bbf7b` | 0/69 |
| `rexapu-sdl3.dll` | `e9f45925f0ef120c7a898928b31b2c6ec9cfa1cc4d1d0f1bff66e758128db7c7` | 1/69 SecureAge Malicious |
| `rexhid-xinput.dll` | `cfc22401d2577d0efa213143410e6d82a8c806708f1e09c6ebb1a26c7f2e9900` | 1/68 SecureAge Malicious |
| `rexui-sdl3.dll` | `40b0a9f0dc38d0ff1b2b5896ed9233285ec626e32ee23b9307ec2dc876260ed7` | 1/69 SecureAge Malicious |
| The other 16 DLLs | in the audit report | 0/69 (`rexgpu-xenos-vulkan.dll`: 0/68) |

- **Two separate detections.** Microsoft flagged the ZIP (1/64) and none of its programs or DLLs; the latest analysis of the
  same file reported 0/63, and the earlier result is kept in the scan record. SecureAge flags three DLLs and is not recorded
  as flagging the ZIP. Nothing connects the two. The cause of neither is established, and the disappearance of the first
  does not prove a false positive. The three DLL detections stay unresolved, so `-RequireScans` still fails.
- **The three DLLs.** Each is one small SDK driver (SDL3 audio output, XInput gamepads, SDL3 window and dialogs) over
  `rexbase.dll`. They share with the other SDK modules the logging headers, the allocator stub and the static part of the
  Visual C++ library, and nothing is used by these three alone. `rexhid-xinput.dll` and `rexui-sdl3.dll` import nothing that the
  official 0.15.0 files do not; `rexapu-sdl3.dll` adds the settings functions of `rexbase.dll`, a device name query and a mutex,
  from patch 0120. None imports networking, process creation or registry functions. `rexhid-xinput.dll` has no patch of its own;
  the others have two (`rexapu-sdl3.dll`: 0119, 0120; `rexui-sdl3.dll`: 0084, 0179).
- **Source to binary.** The source tree is the pinned commit plus the 147 Windows patches with no other difference, and its
  SDL3 is the official `release-3.4.14` commit plus the build-file patch 0164. Between 98.4% and 99.2% of the code of each DLL
  was matched to its object files and the Visual C++ libraries; the rest is import stubs and library code beside them.
- **Other projects.** The twelve other local ReXGlue projects use 0.10.0, whose runtime is a single `rexruntime.dll`, so none has
  these DLLs to compare with.
- **ZIP structure.** 34 entries with the same data in both headers, correct CRCs and no duplicate, comment, extra field or
  unlisted byte. Its files are the staged ones, and the files that are not programs are the repository's.
- **DLLs.** 18 ReXGlue libraries (0.15.0) and SDL3 (3.4.14), all unsigned, as in the stock SDK. Each matches the runtime stamp,
  every imported function exists in the DLL that should export it, and the other imports are Windows or the Visual C++
  Redistributable. `crackdown.exe` links to 7 of them, directly or through another one, and the SDK loads the
  other 12 by name.
- **Contents.** The same 34 files as v1.0.0, with no script and no unexpected file. Outside the programs and DLLs, only the
  version lines of `README.txt` and the SDK and patch references of `THIRD-PARTY-LICENSES.txt` changed.
- **Provenance.** Every DLL is the installed patched runtime, whose recorded inputs match the current patches. The SDK
  archives match the digests GitHub publishes for ReXGlue v0.15.0, and the pinned commit is the one its tag names.
  `crackdown.exe` and `trg-updater.exe` match the local Release build. The Visual Studio clang and LLD are signed by
  Microsoft, and the MSYS2 compiler packages have no altered file.
- **Programs.** No packer, hidden trailing data or section both writable and executable; ASLR and DEP on. `trg-updater.exe` ends with
  its symbol table and 229 zero bytes of `llvm-objcopy` padding (149 in v1.0.0). The new Windows imports come from the crash handler, the LAN sockets, the updater's cache folder and the SDK's own changes.
- **Updater.** HTTPS to GitHub hosts only, checked on every redirect; mandatory SHA-256; validated paths; verified
  replacement with rollback. The test overrides are not in the Release program.
- **Limits.** The builds are not reproducible bit by bit, because the linker records the link time, so this shows that the
  files match the local build, not an independent one. The programs are not digitally signed.
