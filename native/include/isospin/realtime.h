// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ISOSPIN_NONBLOCKING marks a function that runs on the audio thread. Such a
// function must not allocate or free memory, lock a mutex, do file or console
// I/O, throw an exception, or call other functions that can block.
//
// The mark includes noexcept. Put it after the parameter list (and after
// const), on the declaration and on the definition:
//
//     void process(const Controls& c, float* out, int n) ISOSPIN_NONBLOCKING;
//
// With Clang 20 or later, the mark also has [[clang::nonblocking]]. Two
// checks then use it (scripts/check-native.py):
//   - -Wfunction-effects: at compile time, Clang stops when a marked function
//     calls a function that it cannot show to be nonblocking.
//   - -fsanitize=realtime (RealtimeSanitizer): at run time, the test programs
//     stop when a marked function calls malloc, free, a lock or another
//     function that can block.
// With other compilers, the mark is noexcept only. A DSP core can include
// this file: it includes no SuperCollider headers.
#pragma once

#if defined(__clang__) && defined(__has_cpp_attribute)
#    if __has_cpp_attribute(clang::nonblocking)
#        define ISOSPIN_NONBLOCKING noexcept [[clang::nonblocking]]
#    endif
#endif

#ifndef ISOSPIN_NONBLOCKING
#    define ISOSPIN_NONBLOCKING noexcept
#endif
