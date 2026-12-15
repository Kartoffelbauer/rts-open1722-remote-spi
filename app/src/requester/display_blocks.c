#include <zephyr/kernel.h>
#include <zephyr/drivers/display.h>

#include "display_blocks.h"
#include "protocol.h"

#define PANEL_NODE DT_CHOSEN(zephyr_display)

/* A line on the wire: line number, pixels, dummy byte */
#define LINE_LEN (DT_PROP(PANEL_NODE, width) / 8 + 2)
/* Lines per block: the mode byte and the trailer byte also have to fit (71 lines) */
#define MAX_LINES ((PROTOCOL_MAX_PAYLOAD - 2) / LINE_LEN)

static const struct device *const panel = DEVICE_DT_GET(PANEL_NODE);

/* Writes all blocks even if one fails. Returns 0 or the first error. */
static int blocks_write(const struct device *dev, const uint16_t x, const uint16_t y,
			const struct display_buffer_descriptor *desc, const void *buf)
{
	const uint8_t *pixels = buf;
	int result = 0;

	for (uint16_t line = 0; line < desc->height; line += MAX_LINES) {
		struct display_buffer_descriptor block = *desc;

		block.height = MIN(desc->height - line, MAX_LINES);
		block.buf_size = block.height * desc->pitch / 8;

		int ret = display_write(panel, x, y + line, &block, &pixels[line * desc->pitch / 8]);

		if (result == 0) {
			result = ret;
		}
	}

	return result;
}

static void blocks_get_capabilities(const struct device *dev, struct display_capabilities *caps)
{
	display_get_capabilities(panel, caps);
}

static DEVICE_API(display, blocks_api) = {
	.write = blocks_write,
	.get_capabilities = blocks_get_capabilities,
};

DEVICE_DEFINE(blocks, "display_blocks", NULL, NULL, NULL, NULL, POST_KERNEL,
	      CONFIG_DISPLAY_INIT_PRIORITY, &blocks_api);

const struct device *const display_blocks = DEVICE_GET(blocks);
