# HL-IME on Windows

A native C++ Windows Text Services Framework input method for Microsoft Double Pinyin. The
installer includes both desktop DLL architectures for x64 Windows and one shared Compact model
trained and tested before this port. There is no Python runtime, macro keyboard hook, input log,
cloud dependency, or automatic default-keyboard activation.

| Requirement (FR) / design (DP) | Portable decoder | Native TSF front end | Inno Setup installer |
| --- | --- | --- | --- |
| Rank Chinese candidates from keystrokes | X | 0 | 0 |
| Select and commit text inside the current Windows application | X | X | 0 |
| Install and uninstall as a Windows keyboard | 0 | X | X |

## Build

On x64 Windows, use MSVC 2019 16.11 or newer with x64 and x86 desktop tools, the Windows 10 SDK,
Python 3.8+, and an official Inno Setup 6.7.3 compiler. Download [Zstandard
1.5.7](https://github.com/facebook/zstd/releases/tag/v1.5.7) and verify the upstream source tarball
SHA-256 (eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3). No dependency
is required on the installation target other than Windows. Stage the five compact model files
from the 100 MB experiment (not distributed in this source preview); the script requires exact hashes
and never uploads them. Example:

    pwsh -File packaging/windows/build.ps1 -ModelDirectory C:\path\to\compact-model -ZstdSource C:\path\to\zstd-1.5.7 -InnoCompiler C:\path\to\ISCC.exe

The offline installer is written to .build/release. Inno Setup was used for this private preview; review its commercial licensing terms before production distribution. Windows model opening preserves UTF-8 API
paths and uses CreateFileMappingW. The same model formats and scoring coefficients are unchanged.
The installer registers the TSF profile through ITfInputProcessorProfileMgr, and writes only
its own COM classes into the 32-bit and 64-bit registry views. Deinstallation unregisters both
COM views and the profile. Install in Program Files; add the keyboard manually from Chinese
language options, as described in Setup-guide-zh-CN.txt. See [Microsoft's native IME
installation requirements](https://learn.microsoft.com/windows/apps/develop/input/input-method-editor-requirements).

## Verification

The build must pass both x64 and x86 diagnostics before it emits the installer. The native
diagnostic creates an actual TSF document and context in its own process, routes fixed synthetic
keystrokes to the TIP, and verifies candidates, committed Chinese text, cancel/edit behavior,
password routing, and COM object lifetimes. This does not activate the OS input profile or
interact with another application. It separately loads each packaged DLL and checks the COM factory. Both architectures passed these checks in the original Windows test environment. A separate after-install check in Notepad or Word is required
for OS keyboard-list visibility and real app compatibility. No public signing certificate is
bundled; the preview installer is unsigned. Candidate window uses desktop UI; ARM64,
app-container and screen-reader compatibility are not claimed. The compact representation
expands while decoding, so one active process can consume hundreds of MiB; this desktop port
does not introduce a shared background service.
