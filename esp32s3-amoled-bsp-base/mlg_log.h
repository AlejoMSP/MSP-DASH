// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// MegaLogViewer / TunerStudio binary log (.mlg, "MLVLG" format version 2), as rusEFI writes it
// (firmware/console/binary_mlg_log in the rusEFI source). Everything big-endian.
//
//   header   24 bytes: "MLVLG\0", version u16 = 2, timestamp u32 (unix seconds, 0 = unknown), info data start u32
//            (0 = none), data begin index u32 (= 24 + 89 x fields), record length u16 (bytes of one row's values),
//            number of fields u16
//   field    89 bytes each: type u8, name char[34], units char[10], display style u8 (0 = number), scale f32,
//            transform f32, digits s8, category char[34]. Shown value = (raw + transform) x scale.
//   record   block type u8 (0 = data), rolling counter u8, timestamp u16 in 10 us ticks (wraps), the values
//            (record length bytes, in field order), then a 1-byte check: the 8-bit sum of the value bytes only.
//
// Markers are a normal column here (the spec's marker blocks are not used), so nothing in the file depends on a
// layout that could not be checked against a working reader.
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define MLG_HEADER_SIZE 24
#define MLG_FIELD_SIZE 89
#define MLG_RECORD_EXTRA 5      // block type, counter, timestamp (2) before the values, the check byte after
enum { MLG_U08 = 0, MLG_S08 = 1, MLG_U16 = 2, MLG_S16 = 3, MLG_U32 = 4, MLG_S32 = 5, MLG_S64 = 6, MLG_F32 = 7 };

static inline void mlg_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void mlg_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline void mlg_bef32(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); mlg_be32(p, u); }

// The 24-byte file header. unix_time: when the log started (0 if the GPS time is not known yet).
static inline void mlg_header(uint8_t out[MLG_HEADER_SIZE], uint32_t unix_time, uint16_t fields, uint16_t record_len) {
  memcpy(out, "MLVLG", 6);                     // the 6th byte is the end marker
  mlg_be16(out + 6, 2);
  mlg_be32(out + 8, unix_time);
  mlg_be32(out + 12, 0);
  mlg_be32(out + 16, (uint32_t)MLG_HEADER_SIZE + (uint32_t)MLG_FIELD_SIZE * fields);
  mlg_be16(out + 20, record_len);
  mlg_be16(out + 22, fields);
}

// One 89-byte field description. Text longer than its space is cut; the rest is zero-filled.
static inline void mlg_field(uint8_t out[MLG_FIELD_SIZE], uint8_t type, const char *name, const char *units,
                             float scale, float transform, int8_t digits, const char *category) {
  memset(out, 0, MLG_FIELD_SIZE);
  out[0] = type;
  strncpy((char *)out + 1, name ? name : "", 33);        // 34 bytes, always ends with a zero
  strncpy((char *)out + 35, units ? units : "", 9);      // 10 bytes; out[45] stays 0: display as a number
  mlg_bef32(out + 46, scale);
  mlg_bef32(out + 50, transform);
  out[54] = (uint8_t)digits;
  strncpy((char *)out + 55, category ? category : "", 33);
}

// One data record around len bytes of values. Returns its size (len + MLG_RECORD_EXTRA).
static inline size_t mlg_record(uint8_t *out, uint8_t counter, uint16_t ts_10us, const uint8_t *values, uint16_t len) {
  out[0] = 0; out[1] = counter; mlg_be16(out + 2, ts_10us);
  uint8_t sum = 0;
  for (uint16_t i = 0; i < len; i++) { out[4 + i] = values[i]; sum = (uint8_t)(sum + values[i]); }
  out[4 + len] = sum;
  return (size_t)len + MLG_RECORD_EXTRA;
}
