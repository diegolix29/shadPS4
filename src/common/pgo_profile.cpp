// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>

extern "C" {
int __llvm_profile_write_file(void);
void __llvm_profile_set_filename(const char* name);
}

namespace {

// The profile runtime only saves on std::exit, while the emulator closes with std::quick_exit.
// Registering during static initialization makes this run after every other quick_exit handler.
[[maybe_unused]] const int registration = [] {
    if (std::getenv("LLVM_PROFILE_FILE") == nullptr) {
        __llvm_profile_set_filename(PGO_RAW_PROFILE_DIR "/shadps4_%m.profraw");
    }
    return std::at_quick_exit([] { __llvm_profile_write_file(); });
}();

} // namespace
