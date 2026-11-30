#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>

#include "gbb.h"
#include "protocol.h"
#include "transport_udp.h"

#define SPI_NODE DT_NODELABEL(spi1)

/* Positions in the cs-gpios list of SPI1, see nucleo_f439zi_responder.overlay */
#define CS_DISPLAY 0
#define CS_SENSOR  1

/* Both Byte Buses: SPI mode 0, 8-bit words, 1 MHz */
#define SPI_OPERATION    (SPI_OP_MODE_MASTER | SPI_WORD_SET(8))
#define SPI_FREQUENCY_HZ 1000000

/* Payload bytes printed per message, the rest is only counted */
#define LOG_MAX_BYTES 32

struct byte_bus {
	uint16_t id;
	struct spi_config config;
};

/*
 * Byte Bus table (docs/architecture.md, Byte Buses): the SPI settings used on
 * the wire for each byte_bus_id. With GPIO chip selects, the CS polarity comes
 * from the cs-gpios flags in the overlay. SPI_CS_ACTIVE_HIGH only repeats it,
 * like Zephyr's ls0xx driver does.
 */
static const struct byte_bus byte_buses[] = {
	{
		.id = BYTE_BUS_SENSOR,
		.config = {
			.frequency = SPI_FREQUENCY_HZ,
			.operation = SPI_OPERATION | SPI_TRANSFER_MSB,
			.cs = {
				.gpio = GPIO_DT_SPEC_GET_BY_IDX(SPI_NODE, cs_gpios, CS_SENSOR),
				.cs_is_gpio = true,
			},
		},
	},
	{
		.id = BYTE_BUS_DISPLAY,
		.config = {
			.frequency = SPI_FREQUENCY_HZ,
			.operation = SPI_OPERATION | SPI_TRANSFER_LSB | SPI_CS_ACTIVE_HIGH,
			.cs = {
				.gpio = GPIO_DT_SPEC_GET_BY_IDX(SPI_NODE, cs_gpios, CS_DISPLAY),
				/* µs after CS on and before CS off: covers 3 µs setup and 1 µs hold */
				.delay = 3,
				.cs_is_gpio = true,
			},
		},
	},
};

static const struct device *const spi = DEVICE_DT_GET(SPI_NODE);
static const struct gpio_dt_spec err_led = GPIO_DT_SPEC_GET(DT_ALIAS(spi_err_led), gpios);

static struct gbb_stream stream;

/*
 * One received datagram. Without IPv4 fragmentation no datagram is longer than
 * PROTOCOL_MAX_DATAGRAM_LEN, so the largest message the GBB format allows
 * (GBB_MAX_PAYLOAD) can't arrive and needs no room.
 */
static uint8_t rx_buf[PROTOCOL_MAX_DATAGRAM_LEN];
/* Bytes read from the Peripheral, at most PROTOCOL_MAX_PAYLOAD (see gbb_check_request()) */
static uint8_t read_data[PROTOCOL_MAX_PAYLOAD];
/* The GBB Response */
static uint8_t tx_buf[PROTOCOL_MAX_DATAGRAM_LEN];

static void log_bytes(const uint8_t *data, size_t len)
{
	for (size_t i = 0; i < MIN(len, LOG_MAX_BYTES); i++) {
		printk(" %02x", data[i]);
	}
	if (len > LOG_MAX_BYTES) {
		printk(" ... (%u more)", (unsigned int)(len - LOG_MAX_BYTES));
	}
	printk("\n");
}

static void log_request(const struct gbb_msg *req)
{
	if (req->op == GBB_OP_WRITE) {
		printk("Write Request %u: Byte Bus %u, segment_num %u, ms %d\n", req->transaction_num,
		       req->byte_bus_id, req->read_size_segment_num, req->ms);
	} else {
		printk("Read Request %u: Byte Bus %u, read_size 0x%03x (%u bytes), ms %d\n",
		       req->transaction_num, req->byte_bus_id, req->read_size_segment_num,
		       (unsigned int)gbb_read_size_bytes(req->read_size_segment_num), req->ms);
	}

	printk("  %u payload bytes:", (unsigned int)req->payload_len);
	log_bytes(req->payload, req->payload_len);
}

/* Returns the SPI settings of a Byte Bus, or NULL for an unknown byte_bus_id */
static const struct spi_config *find_byte_bus(uint16_t id)
{
	for (size_t i = 0; i < ARRAY_SIZE(byte_buses); i++) {
		if (byte_buses[i].id == id) {
			return &byte_buses[i].config;
		}
	}

	return NULL;
}

/*
 * Runs a checked request as one SPI transfer in one CS assertion: the payload is
 * clocked out, then a Read Request clocks in read_size bytes into read_data.
 * Returns the number of bytes read (0 for a Write Request) or a negative errno.
 */
static int run_transfer(const struct spi_config *config, const struct gbb_msg *req)
{
	size_t read_len = req->op == GBB_OP_READ ? gbb_read_size_bytes(req->read_size_segment_num)
						 : 0;
	const struct spi_buf tx = {.buf = (void *)req->payload, .len = req->payload_len};
	const struct spi_buf_set tx_set = {.buffers = &tx, .count = 1};
	/* The bytes clocked in while the payload goes out are skipped (buf = NULL) */
	const struct spi_buf rx[] = {
		{.buf = NULL, .len = req->payload_len},
		{.buf = read_data, .len = read_len},
	};
	const struct spi_buf_set rx_set = {.buffers = rx, .count = ARRAY_SIZE(rx)};

	int ret = spi_transceive(spi, config, &tx_set, read_len > 0 ? &rx_set : NULL);

	return ret < 0 ? ret : (int)read_len;
}

/* Executes one request and sends the GBB Response to the address it came from */
static void handle_request(int rsp_sock, const struct net_sockaddr_in *from,
			   const struct gbb_msg *req)
{
	const struct spi_config *config = find_byte_bus(req->byte_bus_id);
	int result = gbb_check_request(req, PROTOCOL_MAX_PAYLOAD);

	if (result == 0 && config == NULL) {
		result = -ENODEV;
	}

	if (result == 0) {
		result = run_transfer(config, req);
		gpio_pin_set_dt(&err_led, result < 0);
	}

	/* result is now the number of bytes read, or the reason for err=1 */
	bool err = result < 0;
	int len = gbb_build_response(&stream, req, err, read_data, err ? 0 : result, tx_buf,
				     sizeof(tx_buf));

	if (len < 0) {
		printk("  Response not built (%d)\n", len);
		return;
	}

	int ret = transport_send(rsp_sock, from, tx_buf, len);

	if (ret < 0) {
		printk("  Response not sent (%d)\n", ret);
	} else if (err) {
		printk("  Response err=1 (%d)\n", result);
	} else {
		printk("  Response ok, %d bytes read:", result);
		log_bytes(read_data, result);
	}
}

int main(void)
{
	int sock;
	int rsp_sock;

	if (!device_is_ready(spi) || !gpio_is_ready_dt(&err_led)) {
		printk("Responder init failed: SPI1 or GPIOs not ready\n");
		return 0;
	}

	if (gpio_pin_configure_dt(&err_led, GPIO_OUTPUT_INACTIVE) < 0) {
		printk("Responder init failed: GPIO configuration\n");
		return 0;
	}

	sock = transport_open(PROTOCOL_UDP_PORT, 0);
	/* Annex J.4: a response must not come from 17221, so it gets an ephemeral port */
	rsp_sock = transport_open(0, 0);
	if (sock < 0 || rsp_sock < 0) {
		printk("Responder init failed: socket (%d, %d)\n", sock, rsp_sock);
		return 0;
	}

	stream.stream_id = transport_stream_id(PROTOCOL_STREAM_UNIQUE_ID);

	printk("Responder up on %s:%d, SPI1 with %d CS lines, stream_id %08x%08x\n",
	       CONFIG_NET_CONFIG_MY_IPV4_ADDR, PROTOCOL_UDP_PORT, DT_PROP_LEN(SPI_NODE, cs_gpios),
	       (uint32_t)(stream.stream_id >> 32), (uint32_t)stream.stream_id);

	for (;;) {
		struct net_sockaddr_in from;
		struct gbb_msg req;
		int len = transport_recv(sock, &from, rx_buf, sizeof(rx_buf));

		if (len < 0) {
			printk("receive failed (%d)\n", len);
			continue;
		}

		if (gbb_parse(rx_buf, len, &req) < 0) {
			printk("dropped %d-byte datagram: not one GBB message in NTSCF v0\n", len);
			continue;
		}

		if (req.rsp) {
			printk("dropped GBB Response %u: the Responder only takes requests\n",
			       req.transaction_num);
			continue;
		}

		log_request(&req);
		handle_request(rsp_sock, &from, &req);
	}
}
