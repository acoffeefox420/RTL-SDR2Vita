#ifndef RTLV_SHARED_H
#define RTLV_SHARED_H

#include <stdint.h>

/*
 * Shared ABI between the user-mode spectrum app and its on-demand SceUsbd
 * kernel helper. Keep this file free of SDK-only types on purpose.
 */

#define RTLV_ARGS_MAGIC 0x52545631u
#define RTLV_CONTROL_MAGIC 0x52544354u
#define RTLV_SHARED_VERSION 1u

#define RTLV_SAMPLE_BYTES 16384u
#define RTLV_RING_SLOTS 32u
#define RTLV_CONTROL_OFFSET 0u
#define RTLV_RING_OFFSET 0x1000u
#define RTLV_SHARED_BYTES 0x82000u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t pid;
    uint32_t ring_addr;
    uint32_t control_addr;
    uint32_t ring_slots;
} RtlvModuleArgs;

typedef struct {
    uint32_t seq;           /* 0 while the producer is rewriting this slot */
    uint32_t bytes;
    uint32_t sample_rate_hz;
    uint32_t flags;
} RtlvSlotHeader;

typedef struct {
    RtlvSlotHeader header;
    uint8_t data[RTLV_SAMPLE_BYTES];
} RtlvRingSlot;

typedef struct {
    int32_t state;          /* 0 idle, 1 streaming, < 0 error */
    uint32_t sample_rate_hz;
    uint32_t center_hz;
    int32_t gain_tenth_db;  /* -1 = automatic */
    int32_t ppm;
    uint32_t published_seq;
    uint32_t copy_errors;
    uint32_t applied_generation;
    uint32_t usb_session;   /* increments after each attach + baseband reinit */
    uint32_t dbg_xfer_err;
    uint32_t dbg_inflight;
    int32_t dbg_last_result;
    int32_t dbg_last_count;
    uint32_t dbg_done_write;
    uint32_t dbg_worker_ticks;
} RtlvStatus;

#define RTLV_RPC_DATA_MAX 64u
#define RTLV_RPC_SPECIAL 0xFFu
#define RTLV_RPC_PAUSE_STREAM 1u
#define RTLV_RPC_RESUME_STREAM 2u
#define RTLV_RPC_STOP_STREAM 3u

/* The producer writes everything after ack_seq; the helper copies only this
 * reply prefix back to user memory. */
typedef struct {
    uint32_t ack_seq;
    int32_t result;
    uint8_t data[RTLV_RPC_DATA_MAX];
    uint32_t reserved;
} RtlvRpcReply;

typedef struct {
    uint32_t request_seq;   /* user increments last, after filling fields */
    uint32_t req_type;
    uint32_t req;
    uint32_t value;
    uint32_t index;
    uint32_t length;
    uint8_t data[RTLV_RPC_DATA_MAX];
    uint32_t reserved;
    RtlvRpcReply reply;      /* helper-owned */
    uint32_t reserved2;
} RtlvRpc;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t requested_generation;
    uint32_t desired_sample_rate_hz;
    uint32_t desired_center_hz;
    int32_t desired_gain_tenth_db;
    int32_t desired_ppm;
    uint32_t start_stream;  /* app sets after tuner init; helper polls while paused */
    RtlvStatus status;       /* helper-owned */
    RtlvRpc rpc;             /* request user-owned, reply helper-owned */
} RtlvControl;

#endif
