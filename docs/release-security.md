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

## Current release

The v1.1.0 release notes show the two published packages, each with its SHA-256 and VirusTotal link:

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Crackdown-v1.1.0-windows-x64.zip` | `bd46f3bee0c33af88c690f2e260bf8245cf06b0156f511deba158c158a690fc7` | [0/63](https://www.virustotal.com/gui/file/bd46f3bee0c33af88c690f2e260bf8245cf06b0156f511deba158c158a690fc7?nocache=1) |
| `CrackdownRecompiled-v1.1.0-x86_64.AppImage` | `e4dbb4740fcbae1fe3a65c43d825f433e2fa523068492621b5875a1eb4413ff9` | [0/64](https://www.virustotal.com/gui/file/e4dbb4740fcbae1fe3a65c43d825f433e2fa523068492621b5875a1eb4413ff9) |

The per-file results, the earlier results and the audit evidence stay in the local `dist\Crackdown-v<version>-virustotal.json`
and `dist\Crackdown-v<version>-release-audit.md`, and are not part of the player-facing notes.
