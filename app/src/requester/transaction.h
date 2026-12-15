#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Opens the socket to the Responder and sets up the link LEDs. Call it once,
 * before the first transaction_run(). Returns 0 or a negative errno.
 */
int transaction_init(void);

/*
 * Sends one GBB Request to a Byte Bus and waits for its GBB Response: a Read
 * Request if rx_len isn't 0, otherwise a Write Request. tx is clocked out first,
 * then rx_len bytes are read into rx.
 *
 * Can be called from any thread, also from one with a small stack. Transactions
 * run one at a time. The link LEDs show the outcome.
 *
 * Returns 0, or for a Failed Transaction
 *   -EAGAIN   no response within PROTOCOL_TIMEOUT_MS
 *   -EIO      err=1 or wrong read length
 * or another negative errno if the request wasn't sent.
 */
int transaction_run(uint16_t byte_bus_id, const uint8_t *tx, size_t tx_len, uint8_t *rx,
		    size_t rx_len);
