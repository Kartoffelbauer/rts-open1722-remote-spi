#pragma once

#include <zephyr/device.h>

/*
 * Display device in front of the SHARP Memory Display, for the character
 * framebuffer. The framebuffer writes the whole screen at once, which doesn't fit
 * in one GBB Request, so this device passes it on in blocks of lines that do.
 */
extern const struct device *const display_blocks;
