/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

// Export an ABI shim entry point from a library compiled with
// -fvisibility=hidden.
#define ABI_EXPORT __attribute__((visibility("default")))
