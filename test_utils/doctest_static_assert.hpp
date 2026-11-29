// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#pragma once

#include <doctest/doctest.h>

// Like Catch2's STATIC_CHECK macros, check the expression only at compile time
// and record a successful assertion when the enclosing test case executes.
// These statement macros must be used inside a test case or its helpers.
#define STATIC_CHECK(...) \
    do { \
        static_assert((__VA_ARGS__), #__VA_ARGS__); \
        DOCTEST_CHECK_MESSAGE(true, #__VA_ARGS__); \
    } while (false)

#define STATIC_CHECK_FALSE(...) \
    do { \
        static_assert(!(__VA_ARGS__), "!(" #__VA_ARGS__ ")"); \
        DOCTEST_CHECK_MESSAGE(true, "!(" #__VA_ARGS__ ")"); \
    } while (false)
