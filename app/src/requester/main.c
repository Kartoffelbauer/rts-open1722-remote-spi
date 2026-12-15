#include <stdio.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/display/cfb.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/pm/device.h>

#include "display_blocks.h"
#include "protocol.h"
#include "transaction.h"

#define SENSOR_NODE DT_NODELABEL(bme68x)
#define PANEL_NODE  DT_CHOSEN(zephyr_display)

BUILD_ASSERT(DT_REG_ADDR(SENSOR_NODE) == BYTE_BUS_SENSOR, "reg of the BME68x must be its Byte Bus");
BUILD_ASSERT(DT_REG_ADDR(PANEL_NODE) == BYTE_BUS_DISPLAY, "reg of the display must be its Byte Bus");

/* How often the sensor is read and the display redrawn */
#define UPDATE_PERIOD K_SECONDS(1)

/* A display line has room for 14 characters of the 10x16 font */
#define LINE_SIZE 24

/* Both Peripherals are wired to the Responder, see nucleo_f439zi_requester.overlay */
static const struct device *const sensor = DEVICE_DT_GET(SENSOR_NODE);
static const struct device *const panel = DEVICE_DT_GET(PANEL_NODE);

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_ALIAS(page_button), gpios);
static struct gpio_callback button_cb;

static K_TIMER_DEFINE(update_timer, NULL, NULL);

static void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	/* Placeholder until there is more than one Display Page (task 7) */
	printk("button pressed\n");
}

static int button_init(void)
{
	if (!gpio_is_ready_dt(&button)) {
		return -ENODEV;
	}

	int ret = gpio_pin_configure_dt(&button, GPIO_INPUT);

	if (ret == 0) {
		ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_TO_ACTIVE);
	}
	if (ret < 0) {
		return ret;
	}

	gpio_init_callback(&button_cb, button_pressed, BIT(button.pin));

	return gpio_add_callback(button.port, &button_cb);
}

/*
 * Runs the bme680 driver's power-up again (chip ID, calibration, measurement
 * settings). device_init() only runs once, but this is also needed if the
 * Responder wasn't reachable then, or after the BME68x lost power and with it its
 * settings. Returns 0 or a negative errno.
 */
static int sensor_restart(void)
{
	/* These two only fail if the device is already past that state */
	(void)pm_device_action_run(sensor, PM_DEVICE_ACTION_SUSPEND);
	(void)pm_device_action_run(sensor, PM_DEVICE_ACTION_TURN_OFF);

	int ret = pm_device_action_run(sensor, PM_DEVICE_ACTION_TURN_ON);

	return ret < 0 ? ret : pm_device_action_run(sensor, PM_DEVICE_ACTION_RESUME);
}

/* Formats a channel with two decimals, e.g. "T: 21.53 C" */
static void format_channel(char *line, const char *label, enum sensor_channel chan, const char *unit)
{
	struct sensor_value value = {0};

	sensor_channel_get(sensor, chan, &value);

	int milli = (int)sensor_value_to_milli(&value);

	snprintf(line, LINE_SIZE, "%s: %s%d.%02d %s", label, milli < 0 ? "-" : "",
		 abs(milli) / 1000, abs(milli) % 1000 / 10, unit);
}

/* Shows the last measurement on the display and the console */
static void show_measurement(void)
{
	char lines[4][LINE_SIZE];
	struct sensor_value gas = {0};

	format_channel(lines[0], "T", SENSOR_CHAN_AMBIENT_TEMP, "C");
	format_channel(lines[1], "H", SENSOR_CHAN_HUMIDITY, "%");
	format_channel(lines[2], "P", SENSOR_CHAN_PRESS, "kPa");
	/* Gas resistance: higher means cleaner air */
	sensor_channel_get(sensor, SENSOR_CHAN_GAS_RES, &gas);
	snprintf(lines[3], LINE_SIZE, "G: %d Ohm", gas.val1);

	for (size_t i = 0; i < ARRAY_SIZE(lines); i++) {
		cfb_draw_text(display_blocks, lines[i], 2, 52 + 24 * i);
	}

	printk("%s, %s, %s, %s\n", lines[0], lines[1], lines[2], lines[3]);
}

int main(void)
{
	int ret = button_init();

	if (ret < 0) {
		printk("Requester init failed: button (%d)\n", ret);
		return 0;
	}

	ret = transaction_init();
	if (ret < 0) {
		printk("Requester init failed: link to the Responder (%d)\n", ret);
		return 0;
	}

	/*
	 * Both drivers talk to their Peripheral here. If the Responder isn't
	 * reachable yet, the loop below catches up: it restarts the sensor and
	 * redraws the whole screen.
	 */
	bool sensor_ok = device_init(sensor) == 0;

	ret = device_init(panel);
	if (ret == 0) {
		ret = cfb_framebuffer_init(display_blocks);
	}
	if (ret < 0) {
		printk("Requester init failed: display (%d)\n", ret);
		return 0;
	}

	printk("Requester up\n");

	k_timer_start(&update_timer, K_NO_WAIT, UPDATE_PERIOD);

	for (;;) {
		k_timer_status_sync(&update_timer);

		if (!sensor_ok) {
			sensor_ok = sensor_restart() == 0;
		}
		if (sensor_ok) {
			sensor_ok = sensor_sample_fetch(sensor) == 0;
		}

		cfb_framebuffer_clear(display_blocks, false);
		cfb_draw_text(display_blocks, "Air Quality", 17, 20);
		if (sensor_ok) {
			show_measurement();
		} else {
			printk("BME68x not readable, trying again\n");
			cfb_draw_text(display_blocks, "Sensor error", 12, 76);
		}
		cfb_framebuffer_finalize(display_blocks);
	}
}
