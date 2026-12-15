#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#include "gbb.h"
#include "protocol.h"
#include "transaction.h"
#include "transport_udp.h"

/*
 * Every transaction runs in this thread: the caller can be the ls0xx driver's
 * VCOM thread, and its 512-byte stack is too small for the network stack.
 */
#define THREAD_STACK_SIZE 2048
#define THREAD_PRIORITY   K_PRIO_PREEMPT(0)

static const struct gpio_dt_spec ok_led = GPIO_DT_SPEC_GET(DT_ALIAS(link_ok_led), gpios);
static const struct gpio_dt_spec err_led = GPIO_DT_SPEC_GET(DT_ALIAS(link_err_led), gpios);

static K_THREAD_STACK_DEFINE(thread_stack, THREAD_STACK_SIZE);
static struct k_work_q thread;

static struct net_sockaddr_in responder;
static int sock = -1;
static struct gbb_stream stream;

static uint8_t tx_buf[PROTOCOL_MAX_DATAGRAM_LEN];
static uint8_t rx_buf[PROTOCOL_MAX_DATAGRAM_LEN];

/* The transaction handed to the thread, protected by lock until done is given */
static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(done, 0, 1);
static struct {
	uint16_t byte_bus_id;
	const uint8_t *tx;
	size_t tx_len;
	uint8_t *rx;
	size_t rx_len;
	int result;
} job;

/*
 * Waits for the response to req. Datagrams that aren't its response (stale or
 * unrelated) are skipped. Returns 0 with rsp filled, -EIO for err=1 or a wrong
 * read length, -EAGAIN on timeout or another negative errno.
 */
static int wait_response(const struct gbb_msg *req, struct gbb_msg *rsp)
{
	int64_t deadline = k_uptime_get() + PROTOCOL_TIMEOUT_MS;

	/* Skipped datagrams don't extend the wait by more than one receive timeout */
	do {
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
	} while (k_uptime_get() < deadline);

	return -EAGAIN;
}

/* Sends job's request and waits for the response. Returns like transaction_run(). */
static int exchange(void)
{
	struct gbb_msg req;
	struct gbb_msg rsp;
	int len;

	if (job.rx_len > 0) {
		len = gbb_build_read_request(&stream, job.byte_bus_id, job.tx, job.tx_len,
					     job.rx_len, tx_buf, sizeof(tx_buf), &req);
	} else {
		len = gbb_build_write_request(&stream, job.byte_bus_id, job.tx, job.tx_len, tx_buf,
					      sizeof(tx_buf), &req);
	}

	if (len < 0) {
		printk("Byte Bus %u: request not built (%d)\n", job.byte_bus_id, len);
		return len;
	}

	int ret = transport_send(sock, &responder, tx_buf, len);

	if (ret < 0) {
		printk("Byte Bus %u: request %u not sent (%d)\n", job.byte_bus_id,
		       req.transaction_num, ret);
		return ret;
	}

	ret = wait_response(&req, &rsp);

	if (ret == -EAGAIN) {
		printk("Byte Bus %u: no response to request %u within %d ms\n", job.byte_bus_id,
		       req.transaction_num, PROTOCOL_TIMEOUT_MS);
	} else if (ret == -EIO) {
		printk("Byte Bus %u: request %u failed: err=%d, %u bytes\n", job.byte_bus_id,
		       req.transaction_num, rsp.err, (unsigned int)rsp.payload_len);
	} else if (ret < 0) {
		printk("Byte Bus %u: receive failed (%d)\n", job.byte_bus_id, ret);
	} else if (job.rx_len > 0) {
		/* gbb_match_response() checked that the payload has exactly rx_len bytes */
		memcpy(job.rx, rsp.payload, job.rx_len);
	}

	return ret;
}

static void run_job(struct k_work *work)
{
	job.result = exchange();

	if (job.result == 0) {
		gpio_pin_toggle_dt(&ok_led);
	}
	gpio_pin_set_dt(&err_led, job.result < 0);

	k_sem_give(&done);
}

static K_WORK_DEFINE(job_work, run_job);

int transaction_run(uint16_t byte_bus_id, const uint8_t *tx, size_t tx_len, uint8_t *rx,
		    size_t rx_len)
{
	/* The raw read_size field counts KiB from 0x800 on, so it only takes plain byte counts */
	if (rx_len > PROTOCOL_MAX_PAYLOAD || tx_len > PROTOCOL_MAX_PAYLOAD) {
		return -EMSGSIZE;
	}

	if (sock < 0) {
		return -ENOTCONN;
	}

	k_mutex_lock(&lock, K_FOREVER);

	job.byte_bus_id = byte_bus_id;
	job.tx = tx;
	job.tx_len = tx_len;
	job.rx = rx;
	job.rx_len = rx_len;

	k_work_submit_to_queue(&thread, &job_work);
	k_sem_take(&done, K_FOREVER);

	int result = job.result;

	k_mutex_unlock(&lock);

	return result;
}

int transaction_init(void)
{
	if (!gpio_is_ready_dt(&ok_led) || !gpio_is_ready_dt(&err_led)) {
		return -ENODEV;
	}

	int ret = gpio_pin_configure_dt(&ok_led, GPIO_OUTPUT_INACTIVE);

	if (ret == 0) {
		ret = gpio_pin_configure_dt(&err_led, GPIO_OUTPUT_INACTIVE);
	}
	if (ret < 0) {
		return ret;
	}

	ret = transport_addr(&responder, CONFIG_NET_CONFIG_PEER_IPV4_ADDR, PROTOCOL_UDP_PORT);
	if (ret < 0) {
		return ret;
	}

	stream.stream_id = transport_stream_id(PROTOCOL_STREAM_UNIQUE_ID);

	k_work_queue_start(&thread, thread_stack, K_THREAD_STACK_SIZEOF(thread_stack),
			   THREAD_PRIORITY, &(struct k_work_queue_config){.name = "transaction"});

	sock = transport_open(0, PROTOCOL_TIMEOUT_MS);
	if (sock < 0) {
		return sock;
	}

	printk("Sending to %s:%d, stream_id %08x%08x\n", CONFIG_NET_CONFIG_PEER_IPV4_ADDR,
	       PROTOCOL_UDP_PORT, (uint32_t)(stream.stream_id >> 32), (uint32_t)stream.stream_id);

	return 0;
}
