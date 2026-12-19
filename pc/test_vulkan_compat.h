/* SPDX-License-Identifier: GPL-2.0-or-later
 * Force-included into the PS4 Core tests that open a Vulkan device. They are built with assertions
 * and the GPU library without, and NDEBUG changes the layout of Vulkan-Hpp's dispatcher. On Linux the
 * library is a separate file with its own copy; on Windows both share one, so the layouts must match.
 * The tests' own assertions stay on. */
#ifndef VICTORY_TEST_VULKAN_COMPAT_H
#define VICTORY_TEST_VULKAN_COMPAT_H
#define NDEBUG
#include "video_core/renderer_vulkan/vk_common.h"
#undef NDEBUG
#include <cassert>
#endif
