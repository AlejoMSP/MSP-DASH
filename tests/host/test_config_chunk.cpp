// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Round-trips a config blob through cfg_chunk_build()/cfg_recv_begin()/cfg_recv_apply(), including a lost chunk,
// a corrupted chunk, a resend mid-transfer, and the over-the-cap case. Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_config_chunk.cpp
#include "config_chunk.h"
#include <stdio.h>
#include <vector>
#include <string>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

static std::vector<uint8_t> makeBlob(size_t n) {
  std::vector<uint8_t> b(n);
  for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(i * 37 + 11);   // not all-zero/all-same: a real check for offsets
  return b;
}

int main() {
  // A full, undisturbed transfer of a few chunks' worth reassembles byte for byte and verifies.
  {
    auto blob = makeBlob(530);   // 3 chunks: 200 + 200 + 130
    int n = cfg_chunk_count((uint32_t)blob.size());
    CHECK(n == 3, "3 chunks for 530 bytes at 200/chunk");
    std::vector<uint8_t> buf(blob.size());
    CfgRecvState st; cfg_recv_reset(&st);
    bool done = false;
    for (int i = 0; i < n; i++) {
      CfgPushPacket p{};
      CHECK(cfg_chunk_build(blob.data(), (uint32_t)blob.size(), i, &p), "build chunk");
      int r = cfg_recv_begin(&st, &p);
      CHECK(r == 1, "begin accepts a normal transfer");
      done = cfg_recv_apply(&st, buf.data(), &p);
    }
    CHECK(done, "all chunks reported received after the last one");
    CHECK(cfg_recv_verify(&st, buf.data()), "CRC matches the reassembled buffer");
    CHECK(buf == blob, "reassembled bytes match the original, including the short last chunk");
  }

  // A dropped chunk: the receiver never says done, and cfg_chunk_missing() names exactly that one chunk.
  {
    auto blob = makeBlob(530);
    std::vector<uint8_t> buf(blob.size());
    CfgRecvState st; cfg_recv_reset(&st);
    bool done = false;
    for (int i = 0; i < 3; i++) {
      if (i == 1) continue;   // chunk 1 never arrives the first time around
      CfgPushPacket p{};
      cfg_chunk_build(blob.data(), (uint32_t)blob.size(), i, &p);
      cfg_recv_begin(&st, &p);
      done = cfg_recv_apply(&st, buf.data(), &p);
    }
    CHECK(!done, "not done with a chunk missing");
    int missing[8], n = cfg_chunk_missing(st.mask, st.chunkTotal, missing, 8);
    CHECK(n == 1 && missing[0] == 1, "cfg_chunk_missing names chunk 1 and only chunk 1");
    // Resend just that one: now it completes and verifies.
    CfgPushPacket p{}; cfg_chunk_build(blob.data(), (uint32_t)blob.size(), 1, &p);
    cfg_recv_begin(&st, &p);
    done = cfg_recv_apply(&st, buf.data(), &p);
    CHECK(done, "done once the missing chunk is resent");
    CHECK(cfg_recv_verify(&st, buf.data()), "CRC matches after the resend");
  }

  // A single flipped byte in transit (not in the chunk logic - simulating radio noise hitting the payload) fails
  // the CRC check even though every chunk "arrived": this is the whole point of carrying the CRC at all.
  {
    auto blob = makeBlob(300);
    std::vector<uint8_t> buf(blob.size());
    CfgRecvState st; cfg_recv_reset(&st);
    bool done = false;
    for (int i = 0; i < 2; i++) {
      CfgPushPacket p{};
      cfg_chunk_build(blob.data(), (uint32_t)blob.size(), i, &p);
      if (i == 1) p.data[5] ^= 0xFF;   // corrupt one payload byte after it left the sender
      cfg_recv_begin(&st, &p);
      done = cfg_recv_apply(&st, buf.data(), &p);
    }
    CHECK(done, "every chunk index still reports received");
    CHECK(!cfg_recv_verify(&st, buf.data()), "but the CRC catches the corrupted byte");
  }

  // A transfer that would need more than CFG_CHUNK_MAX_CHUNKS is refused up front, not partway through.
  {
    uint32_t tooBig = (uint32_t)(CFG_CHUNK_MAX_CHUNKS + 1) * CFG_CHUNK_DATA_MAX;
    CfgRecvState st; cfg_recv_reset(&st);
    CfgPushPacket p{}; p.magic = CFG_PUSH_MAGIC; p.totalLen = tooBig;
    p.crc32 = 0; p.chunkTotal = (uint16_t)cfg_chunk_count(tooBig); p.chunkIndex = 0; p.chunkLen = CFG_CHUNK_DATA_MAX;
    int r = cfg_recv_begin(&st, &p);
    CHECK(r == 0, "a transfer past the chunk cap is refused, not accepted");
  }

  // A brand new transfer (different crc32) while the old one is still incomplete clashes; a transfer that just
  // finished (every bit already set) does not - the hub re-pushing after an ack is a normal case, not a clash.
  {
    auto a = makeBlob(50), b = makeBlob(60);
    std::vector<uint8_t> bufA(a.size());
    CfgRecvState st; cfg_recv_reset(&st);
    CfgPushPacket pa{}; cfg_chunk_build(a.data(), (uint32_t)a.size(), 0, &pa);
    cfg_recv_begin(&st, &pa); cfg_recv_apply(&st, bufA.data(), &pa);   // a is one chunk; fully received

    CfgPushPacket pb{}; cfg_chunk_build(b.data(), (uint32_t)b.size(), 0, &pb);
    int r = cfg_recv_begin(&st, &pb);
    CHECK(r == 1, "a new transfer is accepted once the previous one finished");
  }
  {
    auto a = makeBlob(530), b = makeBlob(60);   // a needs 3 chunks: still incomplete after just chunk 0
    std::vector<uint8_t> bufA(a.size());
    CfgRecvState st; cfg_recv_reset(&st);
    CfgPushPacket pa{}; cfg_chunk_build(a.data(), (uint32_t)a.size(), 0, &pa);
    cfg_recv_begin(&st, &pa); cfg_recv_apply(&st, bufA.data(), &pa);

    CfgPushPacket pb{}; cfg_chunk_build(b.data(), (uint32_t)b.size(), 0, &pb);
    int r = cfg_recv_begin(&st, &pb);
    CHECK(r == -1, "a different, unrelated transfer while one is still incomplete is reported as a clash");
  }

  // Known-answer CRC32 (standard IEEE/zlib test vector): crc32("123456789") == 0xCBF43926.
  CHECK(cfg_crc32("123456789", 9) == 0xCBF43926u, "CRC32 matches the standard check string");

  printf("%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
