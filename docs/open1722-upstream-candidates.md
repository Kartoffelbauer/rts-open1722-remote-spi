# Open1722 Upstream Candidates

Candidate pull requests to the [Open1722](https://github.com/COVESA/Open1722) library (`include/avtp/` and its cmocka tests in `unit/`). 

| # | Candidate | Upstream file | Source in this repo | Status |
|---|---|---|---|---|
| 1 | [Read size in bytes](#1-read-size-in-bytes) | `acf/Gbb.h`, `acf/Abb.h` | `gbb_read_size_bytes()` | [PR open](https://github.com/COVESA/Open1722/pull/239) - Tristan |
| 2 | [Const payload pointers](#2-const-payload-pointers) | all format headers | `write_datagram()` | [PR open](https://github.com/COVESA/Open1722/pull/240) - Tristan |
| 3 | [Byte bus length limits](#3-byte-bus-length-limits) | `acf/Gbb.h`, `acf/Abb.h` | `GBB_MAX_PAYLOAD`, `datagram_len()` | WIP - Tristan |
| 4 | [Annex J port constants](#4-annex-j-port-constants) | `Udp.h` | `PROTOCOL_UDP_PORT` | Not Started |
| 5 | [StreamID from MAC address and UniqueID](#5-streamid-from-mac-address-and-uniqueid) | `Utils.h` | `transport_stream_id()` | Not Started |
| 6 | [Byte-exact GBB tests](#6-byte-exact-gbb-tests) | `unit/test-gbb.c` | `app/tests/common/src/test_data.c` | Not Started |

## 1. Read size in bytes

**Gap:** `Avtp_Gbb_GetReadSize()` and `Avtp_Abb_GetReadSize()` return the raw 12-bit read_size/segment_num field. Bit 11 switches the unit to KiB, so every caller decodes the field itself.

**Source:** [`gbb_read_size_bytes()`](../app/src/common/gbb.c#L200)

**Spec (§9.4.14.14):**
- read_size[11] = 0: read_size[10:0] counts bytes, 0 to 2047.
- read_size[11] = 1: read_size[10:0] counts KiB. A value of 0 also means 1 KiB, and the response may not be segmented.
- read_size limits the response: it may carry less data.

ABB has the same field (§9.4.15.1).

**Change:** add `Avtp_Gbb_GetReadSizeInBytes()` and `Avtp_Abb_GetReadSizeInBytes()`, both returning `uint32_t`.

| Raw field | Bytes |
|---|---|
| `0x000` | 0 |
| `0x001` | 1 |
| `0x7FF` | 2047 |
| `0x800` | 1024, no segmented response |
| `0x801` | 1024 |
| `0x802` | 2048 |
| `0xFFF` | 2,096,128 (2047 KiB) |

The largest value needs 32 bits. The byte count is the same for `0x800` and `0x801`, so a caller that needs the "no segmented response" case reads the raw field. The change adds only the getter, because a byte count has more than one valid encoding (1024 bytes is `0x400` or `0x801`).

**Tests:** the table above, for GBB and ABB.

## 2. Const payload pointers

**Gap:** every `*_SetPayload()` and `*_CreateAcfMessage()` in `include/avtp` that takes a payload takes `uint8_t *payload`. That's 56 functions: 41 `SetPayload` (14 of them `_V0`/`_V1` variants) and 15 `CreateAcfMessage`. They only read from the pointer: it is the source of a `memcpy`, either directly or through the `_V0`/`_V1` variant. A caller holding `const` data needs a cast.

**Source:** [`write_datagram()`](../app/src/common/gbb.c#L71) copies the payload with its own `memcpy` instead of calling `Avtp_Gbb_SetPayload()`, because `struct gbb_msg` holds a `const uint8_t *`.

**Change:** `const uint8_t *payload` in all 56 functions. C and C++ convert `uint8_t *` to `const uint8_t *` implicitly, so existing calls still compile. Code that stores one of these functions in a function pointer of the old type stops compiling.

**Tests:** the existing unit tests cover the behaviour.

## 3. Byte bus length limits

**Gap:** `Gbb.h` and `Abb.h` have no constant for the largest payload, and `Avtp_Gbb_SetPayloadLength()` / `Avtp_Abb_SetPayloadLength()` don't check one. `Avtp_SetField()` (`Utils.h`) keeps only the low bits of a value, so the 9-bit acf_msg_length is written modulo 512. For GBB:

| payload_length | Quadlets needed | acf_msg_length written |
|---|---|---|
| 2028 | 511 | 511 |
| 2029 to 2032 | 512 | 0 |
| 2033 | 513 | 1 |

The sender gets no error. The receiver's `Avtp_Gbb_IsValid()` rejects the message, because acf_msg_length is now shorter than the header plus pad.

**Source:** [`GBB_MAX_PAYLOAD` and `GBB_DATAGRAM_LEN`](../app/src/common/gbb.h#L26), [`datagram_len()`](../app/src/common/gbb.c#L27)

**Spec (§9.4.1.3):** acf_msg_length counts the quadlets of the whole ACF message, header included. The field has 9 bits, so the maximum is 511 quadlets, or 2044 bytes.

**Change:**
- `AVTP_GBB_MAX_PAYLOAD_LEN`: 2044 − 16-byte header = 2028.
- `AVTP_ABB_MAX_PAYLOAD_LEN`: 2044 − 8-byte header = 2036.
- `AVTP_GBB_MSG_LEN(len)` and `AVTP_ABB_MSG_LEN(len)`: the header plus `len` rounded up to whole quadlets, for sizing a buffer before building. `GBB_DATAGRAM_LEN` in this repo also counts the Annex J and NTSCF headers. The upstream macros cover only the ACF message.

**Tests:** `AVTP_GBB_MSG_LEN(0)` = 16, `AVTP_GBB_MSG_LEN(1)` = 20, `AVTP_GBB_MSG_LEN(2028)` = 2044. `Avtp_Gbb_SetPayloadLength(pdu, AVTP_GBB_MAX_PAYLOAD_LEN)` gives acf_msg_length 511. The same tests run for ABB.

## 4. Annex J port constants

**Gap:** `Udp.h` describes the Annex J header but has no port numbers. The Zephyr `acf-can-bridge` example has 17220 as its Kconfig default for both directions, and this repo uses 17221.

**Source:** [`PROTOCOL_UDP_PORT`](../app/src/common/protocol.h#L12)

**Spec:**
- §J.5: the destination port depends on the encapsulation style (§4.3.2, Table 7).
  - Continuous: 17220, an IANA-registered application-specific port, or an ephemeral port.
  - Discrete: 17221, an IANA-registered application-specific port, or an ephemeral port.
- §J.4: the source port is an ephemeral port or an IANA-registered application-specific port, never 17220 or 17221.
- Table 7: NTSCF can use either style. The note to Table 7 says NTSCF with discrete encapsulation is a best-effort transport.

**Change:** `AVTP_UDP_PORT_CONTINUOUS` (17220) and `AVTP_UDP_PORT_DISCRETE` (17221) in `Udp.h`, with doc comments citing §J.5 and the §J.4 source-port rule.

## 5. StreamID from MAC address and UniqueID

**Gap:** Open1722 has getters and setters for stream_id, but nothing that builds one. The examples take the StreamID from a config value.

**Source:** [`transport_stream_id()`](../app/src/common/transport_udp.c#L78). Its MAC lookup (`net_if_get_link_addr()`) is Zephyr code, while putting the StreamID together is plain C.

**Spec (§4.6, Figure 8):** a StreamID is the 48-bit MacAddress followed by the 16-bit UniqueID, built as defined in IEEE 802.1Q-2022 §46.2.3.1. The MacAddress is typically the Talker's MAC address.

**Change:** `Avtp_StreamId_Create(const uint8_t macAddress[6], uint16_t uniqueId)` in `Utils.h`, returning `uint64_t`.

**Tests:** MAC address `00:11:22:33:44:55` with UniqueID `0x0001` gives `0x0011223344550001`.

## 6. Byte-exact GBB tests

**Gap:** `unit/test-gbb.c` checks one field at a time, against byte arrays where only that field is set. `Test_Gbb_Init` compares the header right after `Avtp_Gbb_Init()`. No test checks the bytes of a complete request or response, with all fields and the payload set.

**Source:** the four golden datagrams in [`test_data.c`](../app/tests/common/src/test_data.c#L10): a write request, a read request, a read response and an error response, written byte by byte from the spec figures. Their GBB message starts at byte 16, after the Annex J header (4 bytes) and the NTSCF v0 header (12 bytes).

**Change:** for each message, build it with Open1722's setters and compare it with `assert_memory_equal`, then read the bytes back with the getters. Together they cover 1 and 3 pad bytes, both `op` values, `rsp` and `err`, and a message without payload.

## Beyond the candidates: request and response builders

`Avtp_Gbb_CreateAcfMessage()` sets only byte_bus_id, op and transaction_num, so a read request (read_size) or a response (rsp, err, segment_num) still needs individual setter calls. In this repo, [`build_request()`](../app/src/common/gbb.c#L81) and [`gbb_build_response()`](../app/src/common/gbb.c#L134) build these messages, and [`gbb_match_response()`](../app/src/common/gbb.c#L234) matches a response to its request (§9.4.14.9). Together they make a request/response API built on candidates 1 to 3.
