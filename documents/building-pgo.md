<!--
SPDX-FileCopyrightText: 2025 shadPS4 Emulator Project
SPDX-License-Identifier: GPL-2.0-or-later
-->

# Build shadPS4 with profile-guided optimization (PGO)

PGO requires Clang. Collect a separate profile on each operating system, and use the same Clang version for every step.
On Ubuntu and Debian, also install `llvm-<version>` and `libclang-rt-<version>-dev`.

## 1. Build the instrumented emulator

Build the `x64-Clang-Release-Qt-PGO-Generate` configuration, or add `-DENABLE_PGO=GENERATE` to your usual CMake arguments.
This build runs noticeably slower than a normal one.

## 2. Collect profiles

Play normally: boot, load different areas and trigger new shaders. Then close the game window or stop it from the launcher.
A session that crashes or is force-closed is not recorded.

Profiles are saved in `pgo-profiles` inside the build folder, and later sessions add to them.
To save them elsewhere, for example on another machine, set the `LLVM_PROFILE_FILE` environment variable to a path such as `/home/user/shadps4_%m.profraw`, then copy the files into `pgo-profiles`.

## 3. Merge the profiles

Build the `pgo-merge` target in the same build folder:

`cmake --build Build/x64-Clang-Release-Qt-PGO-Generate --target pgo-merge`

This writes `pgo/windows.profdata` or `pgo/linux.profdata` in the source folder. Set `PGO_PROFILE` to use another path.

## 4. Build the optimized emulator

Build the `x64-Clang-Release-Qt-PGO-Use` configuration, or use `-DENABLE_PGO=USE`.
Everything is rebuilt whenever the merged profile changes.

Functions changed after the profile was collected still compile, but without profile data, so collect a new profile after large changes.
When comparing against a normal build, use the same LTO setting for both.
