// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// config_chunk.h (hub 88 / screens 260) - pushes a gauge config (the same JSON gauge_config.cpp already loads and
// saves) from the hub to one screen over ESP-NOW, in pieces small enough for a single ESP-NOW packet (250 bytes),
// with a CRC32 over the whole blob so a dropped or corrupted chunk cannot apply a half-written config. Pure C++,
// no Arduino/network/file code: the hub and the screen each wire this to their own esp_now_send/recv and to
// gauge_config.cpp's load/save. Host-tested (tests/host/test_config_chunk.cpp).
//
// Shape of a transfer: the hub sends CfgPushPacket, one per chunk, chunkIndex 0..chunkTotal-1, every chunk carrying
// the same totalLen/crc32 (so a screen that missed the first chunk still knows the whole transfer's shape). The
// screen collects chunks into a buffer it owns (PSRAM: a config can run to several KB, more than is worth holding
// in internal RAM twice), tracks which chunk indices have arrived in a bitmap, and once every bit is set, checks
// the CRC before it touches gauge_config.cpp at all. It answers with CfgAckPacket, giving the hub the same bitmap
// back so the hub can resend just the chunks that never arrived, rather than the whole config again. A transfer is
// capped at CFG_CHUNK_MAX_CHUNKS chunks (50 KB), comfortably above web_monitor.cpp's own 32 KB config size limit;
// the cap exists to keep the bitmap a fixed small size, not because anyone expects to reach it.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define CFG_CHUNK_DATA_MAX   200   // payload bytes per packet; see the static_assert below for why
// web_monitor.cpp's CONFIG_POST_MAX (the editor's own cap on a saved config) is 32768 bytes: 256 chunks covers
// that with margin to spare (51,200 bytes), so a config the editor would accept can never be refused here.
#define CFG_CHUNK_MAX_CHUNKS 256
#define CFG_CHUNK_MASK_BYTES (CFG_CHUNK_MAX_CHUNKS / 8)   // 32 bytes: one bit per chunk

// "MSCF": one chunk of a config, hub -> screen (or screen -> screen, if a screen is ever made to relay one).
#define CFG_PUSH_MAGIC 0x4D534346u
typedef struct __attribute__((packed)) {
  uint32_t magic;
  char target[21];       // destination screen name (LinkCmdPacket's addressing); "" is never valid here, unlike LinkCmdPacket
  uint32_t totalLen;     // bytes in the whole JSON blob
  uint32_t crc32;        // CRC32 (IEEE 802.3 / zlib polynomial) of the whole blob
  uint16_t chunkTotal;   // number of chunks in this transfer
  uint16_t chunkIndex;   // 0-based index of this packet's chunk
  uint8_t chunkLen;      // valid bytes in data[] (the last chunk is usually shorter than CFG_CHUNK_DATA_MAX)
  uint8_t data[CFG_CHUNK_DATA_MAX];
} CfgPushPacket;
static_assert(sizeof(CfgPushPacket) <= 250, "an ESP-NOW packet is 250 bytes at most");

// "MSCK": a screen's running status on the transfer it is or was last receiving, screen -> hub.
enum {
  CFG_ACK_RECEIVING = 0,   // still collecting chunks; mask says which have arrived
  CFG_ACK_APPLIED   = 1,   // every chunk arrived, CRC matched, gauge_config accepted and saved it
  CFG_ACK_BAD_CRC   = 2,   // every chunk arrived but the whole-blob CRC did not match
  CFG_ACK_TOO_BIG   = 3,   // chunkTotal/totalLen over this file's limits: never started collecting
  CFG_ACK_REJECTED  = 4,   // gauge_config_apply_and_save_json() itself rejected the JSON (bad shape, etc.)
};
#define CFG_ACK_MAGIC 0x4D53434Bu
typedef struct __attribute__((packed)) {
  uint32_t magic;
  char name[21];                     // the replying screen's own name
  uint32_t crc32;                    // echoes the transfer this ack is about
  uint16_t chunkTotal;               // how many of mask's bits are meaningful
  uint8_t status;                    // one of the CFG_ACK_* values above
  uint8_t mask[CFG_CHUNK_MASK_BYTES]; // bit i set = chunk i has arrived (only meaningful while status == CFG_ACK_RECEIVING)
} CfgAckPacket;
static_assert(sizeof(CfgAckPacket) <= 250, "an ESP-NOW packet is 250 bytes at most");

// ---- CRC32, IEEE 802.3 / zlib polynomial, reflected, no lookup table (a config is a few KB at most: a table buys
// speed this never needs, at the cost of 1 KB of flash/RAM for the table) ----
static inline uint32_t cfg_crc32(const void *data, size_t len) {
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= p[i];
    for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
  }
  return ~crc;
}

static inline int cfg_chunk_count(uint32_t totalLen) {
  return (int)((totalLen + CFG_CHUNK_DATA_MAX - 1) / CFG_CHUNK_DATA_MAX);
}

static inline void cfg_mask_set(uint8_t *mask, int i) { mask[i >> 3] |= (uint8_t)(1u << (i & 7)); }
static inline bool cfg_mask_get(const uint8_t *mask, int i) { return (mask[i >> 3] >> (i & 7)) & 1u; }
static inline bool cfg_mask_all_set(const uint8_t *mask, int chunkTotal) {
  for (int i = 0; i < chunkTotal; i++) if (!cfg_mask_get(mask, i)) return false;
  return true;
}

// ---- hub side: build one chunk's packet for a buffer already held in full ----
// Fills out everything but target (the caller's to set). Returns false (nothing filled) if idx is out of range
// for a totalLen this big, or totalLen needs more chunks than this file supports.
static inline bool cfg_chunk_build(const uint8_t *buf, uint32_t totalLen, int idx, CfgPushPacket *out) {
  int chunkTotal = cfg_chunk_count(totalLen);
  if (chunkTotal <= 0 || chunkTotal > CFG_CHUNK_MAX_CHUNKS || idx < 0 || idx >= chunkTotal) return false;
  out->magic = CFG_PUSH_MAGIC;
  out->totalLen = totalLen;
  out->crc32 = cfg_crc32(buf, totalLen);
  out->chunkTotal = (uint16_t)chunkTotal;
  out->chunkIndex = (uint16_t)idx;
  uint32_t off = (uint32_t)idx * CFG_CHUNK_DATA_MAX;
  uint32_t len = totalLen - off; if (len > CFG_CHUNK_DATA_MAX) len = CFG_CHUNK_DATA_MAX;
  out->chunkLen = (uint8_t)len;
  memcpy(out->data, buf + off, len);
  return true;
}

// Given a screen's last-reported mask, which chunks (of chunkTotal) still need (re)sending. Returns the count
// written to outIdx (capped at maxOut); the hub calls this after a timeout with no fresh ack, or on CFG_ACK_RECEIVING.
static inline int cfg_chunk_missing(const uint8_t *mask, int chunkTotal, int *outIdx, int maxOut) {
  int n = 0;
  for (int i = 0; i < chunkTotal && n < maxOut; i++) if (!cfg_mask_get(mask, i)) outIdx[n++] = i;
  return n;
}

// ---- screen side: a transfer in progress ----
// The caller owns buf (sized at least CFG_CHUNK_MAX_CHUNKS * CFG_CHUNK_DATA_MAX, or totalLen once known - PSRAM:
// gauge_config.cpp's bigAlloc() pattern) and resets/allocates it itself; this struct only tracks progress.
typedef struct {
  bool active;
  uint32_t totalLen;
  uint32_t crc32;
  uint16_t chunkTotal;
  uint8_t mask[CFG_CHUNK_MASK_BYTES];
} CfgRecvState;

static inline void cfg_recv_reset(CfgRecvState *st) { memset(st, 0, sizeof(*st)); }

// Starting a new transfer, or a repeat/resend packet for the one already in progress. Returns: 1 ok (continue
// collecting), 0 too big (chunkTotal/totalLen exceed this file's limits - caller should ack CFG_ACK_TOO_BIG and
// not start), -1 a different transfer already in progress with unseen chunks (caller's call whether to abandon it
// for this new one; this file only reports the clash).
static inline int cfg_recv_begin(CfgRecvState *st, const CfgPushPacket *pkt) {
  int chunkTotal = cfg_chunk_count(pkt->totalLen);
  if (chunkTotal <= 0 || chunkTotal > CFG_CHUNK_MAX_CHUNKS || pkt->chunkTotal != chunkTotal) return 0;
  if (st->active && st->crc32 != pkt->crc32 && !cfg_mask_all_set(st->mask, st->chunkTotal)) return -1;
  if (!st->active || st->crc32 != pkt->crc32) {
    cfg_recv_reset(st);
    st->active = true; st->totalLen = pkt->totalLen; st->crc32 = pkt->crc32; st->chunkTotal = pkt->chunkTotal;
  }
  return 1;
}

// Applies one chunk into buf (which the caller sized for st->totalLen once cfg_recv_begin returned 1) and marks
// it received. Returns true once every chunk for this transfer has arrived (the caller then checks the CRC).
static inline bool cfg_recv_apply(CfgRecvState *st, uint8_t *buf, const CfgPushPacket *pkt) {
  uint32_t off = (uint32_t)pkt->chunkIndex * CFG_CHUNK_DATA_MAX;
  if (off + pkt->chunkLen <= st->totalLen) memcpy(buf + off, pkt->data, pkt->chunkLen);
  cfg_mask_set(st->mask, pkt->chunkIndex);
  return cfg_mask_all_set(st->mask, st->chunkTotal);
}

static inline bool cfg_recv_verify(const CfgRecvState *st, const uint8_t *buf) {
  return cfg_crc32(buf, st->totalLen) == st->crc32;
}
