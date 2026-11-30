#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#include "gbb.h"
#include "protocol.h"
#include "transport_udp.h"

/*
 * Test transaction for task 5: ask the BME68x for its chip ID. Every BME68x
 * answers 0x61, so getting 0x61 back shows that network, GBB and SPI all work.
 *
 * The first SPI byte tells the sensor what to do: bit 7 = read, bits 6..0 =
 * register. The chip_id register is 0x50 on memory page 0 (the page after
 * power-on), so 0x80 | 0x50 = 0xD0 means "read the chip ID".
 */
#define BME68X_CHIP_ID_READ 0xD0 /* "read the chip ID" */
#define BME68X_CHIP_ID      0x61 /* the answer every BME68x gives */

static const struct gpio_dt_spec ok_led = GPIO_DT_SPEC_GET(DT_ALIAS(link_ok_led), gpios);
static const struct gpio_dt_spec err_led = GPIO_DT_SPEC_GET(DT_ALIAS(link_err_led), gpios);
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_ALIAS(page_button), gpios);
static struct gpio_callback button_cb;

/* The bytes sent to the sensor: just the "read the chip ID" command */
static const uint8_t chip_id_cmd[] = {BME68X_CHIP_ID_READ};

static uint8_t tx_buf[GBB_DATAGRAM_LEN(sizeof(chip_id_cmd))];
static uint8_t rx_buf[PROTOCOL_MAX_DATAGRAM_LEN];
static struct gbb_stream stream;

static void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	/* Placeholder until Display Pages exist (task 7) */
	printk("button pressed\n");
}

/*
 * Waits for the response to req. Datagrams that aren't its response (stale or
 * unrelated) are skipped. Returns 0 with rsp filled, -EIO for a Failed
 * Transaction (err=1 or wrong read length), -EAGAIN on timeout or another
 * negative errno.
 */
static int wait_response(int sock, const struct gbb_msg *req, struct gbb_msg *rsp)
{
	for (;;) {
		int len = transport_recv(sock, NULL, rx_buf, sizeof(rx_buf));

		if (len < 0) {
			return len;
		}

		if (gbb_parse(rx_buf, len, rsp) < 0) {
			continue;
		}

		switch (gbb_match_response(req, rsp)) {
		case GBB_MATCH_OK:
			return 0;
		case GBB_MATCH_FAILED:
			return -EIO;
		default:
			break;
		}
	}
}

/* Sends one Read Request for the chip ID and waits for the response. Returns 0 or a negative errno. */
static int read_chip_id(int sock, const struct net_sockaddr_in *responder)
{
	struct gbb_msg req;
	struct gbb_msg rsp;
	/* To the sensor: send chip_id_cmd, then read 1 byte back */
	int len = gbb_build_read_request(&stream, BYTE_BUS_SENSOR, chip_id_cmd, sizeof(chip_id_cmd),
					 1, tx_buf, sizeof(tx_buf), &req);

	if (len < 0) {
		printk("Read Request not built (%d)\n", len);
		return len;
	}

	uint32_t start = k_cycle_get_32();
	int ret = transport_send(sock, responder, tx_buf, len);

	if (ret < 0) {
		printk("Read Request %u not sent (%d)\n", req.transaction_num, ret);
		return ret;
	}

	ret = wait_response(sock, &req, &rsp);

	uint32_t rtt_us = k_cyc_to_us_floor32(k_cycle_get_32() - start);

	if (ret == -EAGAIN) {
		printk("Read Request %u: no response within %d ms\n", req.transaction_num,
		       PROTOCOL_TIMEOUT_MS);
	} else if (ret == -EIO) {
		printk("Read Request %u failed: err=%d, %u bytes\n", req.transaction_num, rsp.err,
		       (unsigned int)rsp.payload_len);
	} else if (ret < 0) {
		printk("Read Request %u: receive failed (%d)\n", req.transaction_num, ret);
	} else {
		printk("Read Request %u: chip ID 0x%02x%s, RTT %u us\n", req.transaction_num,
		       rsp.payload[0], rsp.payload[0] == BME68X_CHIP_ID ? "" : " (expected 0x61)",
		       rtt_us);
	}

	return ret;
}

int main(void)
{
	struct net_sockaddr_in responder;
	int sock;

	if (!gpio_is_ready_dt(&ok_led) || !gpio_is_ready_dt(&err_led) || !gpio_is_ready_dt(&button)) {
		printk("Requester init failed: GPIOs not ready\n");
		return 0;
	}

	if (gpio_pin_configure_dt(&ok_led, GPIO_OUTPUT_INACTIVE) < 0 ||
	    gpio_pin_configure_dt(&err_led, GPIO_OUTPUT_INACTIVE) < 0 ||
	    gpio_pin_configure_dt(&button, GPIO_INPUT) < 0 ||
	    gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_TO_ACTIVE) < 0) {
		printk("Requester init failed: GPIO configuration\n");
		return 0;
	}

	gpio_init_callback(&button_cb, button_pressed, BIT(button.pin));
	gpio_add_callback(button.port, &button_cb);

	if (transport_addr(&responder, CONFIG_NET_CONFIG_PEER_IPV4_ADDR, PROTOCOL_UDP_PORT) < 0) {
		printk("Requester init failed: bad Responder address\n");
		return 0;
	}

	sock = transport_open(0, PROTOCOL_TIMEOUT_MS);
	if (sock < 0) {
		printk("Requester init failed: socket (%d)\n", sock);
		return 0;
	}

	stream.stream_id = transport_stream_id(PROTOCOL_STREAM_UNIQUE_ID);

	printk("Requester up, sending to %s:%d, stream_id %08x%08x\n",
	       CONFIG_NET_CONFIG_PEER_IPV4_ADDR, PROTOCOL_UDP_PORT,
	       (uint32_t)(stream.stream_id >> 32), (uint32_t)stream.stream_id);

	/*
	 * Task 5: one chip ID read per second. Green toggles on each successful
	 * response, red stays on after a Failed Transaction until the next success.
	 */
	for (;;) {
		int ret = read_chip_id(sock, &responder);

		if (ret == 0) {
			gpio_pin_toggle_dt(&ok_led);
		}
		gpio_pin_set_dt(&err_led, ret < 0);
		k_msleep(1000);
	}
}
