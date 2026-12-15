/*
 * The GBB SPI Controller (docs/architecture.md): a Zephyr SPI controller driver
 * that carries out each CS window as one GBB Request. The slave number of a
 * device (its devicetree reg) is its byte_bus_id.
 */
#define DT_DRV_COMPAT rts_gbb_spi

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>

#include "protocol.h"
#include "transaction.h"

struct gbb_spi_data {
	/*
	 * Held during each transfer. After a transfer with SPI_HOLD_ON_CS the thread
	 * keeps it until spi_release(), so no other thread gets into its CS window:
	 * ls0xx gives its own semaphore before it releases the bus.
	 */
	struct k_mutex lock;
	/* A CS window is open, and the thread that holds lock opened it */
	bool window_open;
	/* First error in the window: it isn't sent then */
	int window_err;
	/* The window's Byte Bus and the bytes to clock out */
	uint16_t byte_bus_id;
	size_t tx_len;
	uint8_t tx[PROTOCOL_MAX_PAYLOAD];
	/* The bytes read from the Peripheral */
	uint8_t rx[PROTOCOL_MAX_PAYLOAD];
};

static size_t total_len(const struct spi_buf_set *set)
{
	size_t len = 0;

	for (size_t i = 0; set != NULL && i < set->count; i++) {
		len += set->buffers[i].len;
	}

	return len;
}

/* Appends the transmit buffers to the window. Returns 0 or -EMSGSIZE. */
static int append_tx(struct gbb_spi_data *data, const struct spi_buf_set *tx_bufs)
{
	if (total_len(tx_bufs) > sizeof(data->tx) - data->tx_len) {
		return -EMSGSIZE;
	}

	for (size_t i = 0; tx_bufs != NULL && i < tx_bufs->count; i++) {
		const struct spi_buf *buf = &tx_bufs->buffers[i];

		/* A NULL buffer means: send zeros */
		if (buf->buf == NULL) {
			memset(&data->tx[data->tx_len], 0, buf->len);
		} else {
			memcpy(&data->tx[data->tx_len], buf->buf, buf->len);
		}
		data->tx_len += buf->len;
	}

	return 0;
}

/*
 * Copies the bytes read into the receive buffers. Their first skip bytes belong
 * to the transmit part: GBB doesn't carry those, so they stay unchanged.
 */
static void copy_rx(const struct gbb_spi_data *data, const struct spi_buf_set *rx_bufs, size_t skip)
{
	const uint8_t *src = data->rx;

	for (size_t i = 0; i < rx_bufs->count; i++) {
		const struct spi_buf *buf = &rx_bufs->buffers[i];
		size_t skipped = MIN(skip, buf->len);
		size_t len = buf->len - skipped;

		if (buf->buf != NULL) {
			memcpy((uint8_t *)buf->buf + skipped, src, len);
		}
		skip -= skipped;
		src += len;
	}
}

/* Sends the window as one GBB Request, reading rx_len bytes after the transmitted ones */
static int send_window(struct gbb_spi_data *data, size_t rx_len)
{
	if (data->window_err < 0) {
		return data->window_err;
	}

	if (data->tx_len == 0 && rx_len == 0) {
		return 0;
	}

	return transaction_run(data->byte_bus_id, data->tx, data->tx_len, data->rx, rx_len);
}

static int gbb_spi_transceive(const struct device *dev, const struct spi_config *config,
			      const struct spi_buf_set *tx_bufs, const struct spi_buf_set *rx_bufs)
{
	struct gbb_spi_data *data = dev->data;
	bool hold = config->operation & SPI_HOLD_ON_CS;
	size_t tx_len = total_len(tx_bufs);
	size_t rx_len = total_len(rx_bufs);

	if (SPI_WORD_SIZE_GET(config->operation) != 8 ||
	    SPI_OP_MODE_GET(config->operation) != SPI_OP_MODE_MASTER ||
	    (!hold && (config->operation & SPI_LOCK_ON))) {
		return -ENOTSUP;
	}

	/*
	 * A Read Request only returns what comes after the transmitted bytes, so
	 * receiving just during them (full duplex) can't work. Reading with CS held
	 * would need an answer before the window is complete.
	 */
	if (rx_len > 0 && (rx_len <= tx_len || hold)) {
		return -ENOTSUP;
	}

	k_mutex_lock(&data->lock, K_FOREVER);

	bool was_open = data->window_open;

	if (was_open && data->byte_bus_id != config->slave) {
		k_mutex_unlock(&data->lock);
		return -EBUSY;
	}

	if (!was_open) {
		data->byte_bus_id = config->slave;
		data->tx_len = 0;
		data->window_err = 0;
	}

	int ret = append_tx(data, tx_bufs);

	if (ret < 0) {
		data->window_err = ret;
	}

	if (hold) {
		data->window_open = true;
		if (was_open) {
			/* The lock from opening the window stays */
			k_mutex_unlock(&data->lock);
		}
		return ret;
	}

	size_t read_len = rx_len > 0 ? rx_len - tx_len : 0;

	ret = send_window(data, read_len);
	if (ret == 0 && read_len > 0) {
		copy_rx(data, rx_bufs, tx_len);
	}

	if (was_open) {
		data->window_open = false;
		k_mutex_unlock(&data->lock);
	}
	k_mutex_unlock(&data->lock);

	return ret;
}

/* Ends the caller's CS window and sends it. Does nothing if the caller has none open. */
static int gbb_spi_release(const struct device *dev, const struct spi_config *config)
{
	struct gbb_spi_data *data = dev->data;
	int ret = 0;

	k_mutex_lock(&data->lock, K_FOREVER);

	if (data->window_open) {
		ret = send_window(data, 0);
		data->window_open = false;
		k_mutex_unlock(&data->lock);
	}

	k_mutex_unlock(&data->lock);

	return ret;
}

static int gbb_spi_init(const struct device *dev)
{
	struct gbb_spi_data *data = dev->data;

	return k_mutex_init(&data->lock);
}

static DEVICE_API(spi, gbb_spi_api) = {
	.transceive = gbb_spi_transceive,
	.release = gbb_spi_release,
};

#define GBB_SPI_DEFINE(inst)                                                                       \
	static struct gbb_spi_data gbb_spi_data_##inst;                                            \
	SPI_DEVICE_DT_INST_DEFINE(inst, gbb_spi_init, NULL, &gbb_spi_data_##inst, NULL,            \
				  POST_KERNEL, CONFIG_SPI_INIT_PRIORITY, &gbb_spi_api);

DT_INST_FOREACH_STATUS_OKAY(GBB_SPI_DEFINE)
