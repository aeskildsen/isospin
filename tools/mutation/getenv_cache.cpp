// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A getenv() that keeps its results, for the test programs of a mutation run
// only. The code that Mull's compiler plugin adds calls getenv() each time a
// mutation point runs, to find if the mutant is on. In a loop for each sample
// this makes a DSP test about 95 times slower. Each mutation point gives the
// same name pointer (a constant string), so this getenv() keeps the result for
// each pointer and looks in the environment only once for each name.
//
// The test programs do not change their environment. If a program calls
// setenv(), this getenv() can give an old value.
#include <cstdint>
#include <cstring>

extern char** environ;

namespace {

constexpr unsigned kSlots = 1u << 14;
constexpr unsigned kProbes = 64;

// Zero-initialised before any code runs, so the C library can call getenv()
// during its own start.
const char* gNames[kSlots];
char* gValues[kSlots];

char* lookUp(const char* name) {
    const size_t length = std::strlen(name);
    for (char** entry = environ; entry && *entry; ++entry)
        if (std::strncmp(*entry, name, length) == 0 && (*entry)[length] == '=')
            return *entry + length + 1;
    return nullptr;
}

} // namespace

extern "C" char* getenv(const char* name) {
    if (!name)
        return nullptr;
    uint64_t hash = reinterpret_cast<uintptr_t>(name);
    hash = (hash ^ (hash >> 17)) * 0x9E3779B97F4A7C15ull;
    for (unsigned i = 0; i < kProbes; ++i) {
        const unsigned slot = static_cast<unsigned>(hash + i) & (kSlots - 1);
        if (gNames[slot] == name)
            return gValues[slot];
        if (!gNames[slot]) {
            gValues[slot] = lookUp(name);
            gNames[slot] = name;
            return gValues[slot];
        }
    }
    return lookUp(name);
}
