#include "net.h"
#include <libavutil/imgutils.h>
#include <string.h>
#include <errno.h>
#include <libavutil/base64.h>
#include <stdlib.h> 
#include <sys/socket.h>
#include <sys/time.h>
#include "player.h"


// ##############################################################################
// --- Debugging Helpers ---
// ##############################################################################

static inline uint64_t now_ms(void) {
    struct timeval tv; gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// --- Enhanced packet logging function ---
void log_packet(const char* prefix, const uint8_t *data, int len) {
    printf("%s (%d bytes):\n", prefix, len);
    
    // Print first 32 bytes in hex
    int hex_len = (len < 32) ? len : 32;
    printf("  HEX: ");
    for (int i = 0; i < hex_len; ++i) {
        printf("%02x ", data[i]);
    }
    printf("\n");

    printf("  DEC: ");
    for (int i = 0; i < hex_len; ++i) {
        printf("%3d ", data[i]);
    }
    printf("\n");

    // Print first 32 bytes as ASCII (replacing non-printable with '.')
    printf("  ASC: ");
    for (int i = 0; i < hex_len; ++i) {
        // Check if the character is printable
        if (data[i] >= 32 && data[i] <= 126) {
            printf("%c", data[i]);
        } else {
            printf(".");
        }
    }
    printf("\n");
}

void hexdump(const uint8_t *p, size_t n) {
    for (size_t i=0;i<n && i<64;i++) {
        printf("%02x ", p[i]);
        if ((i+1)%16==0) printf("\n");
    }
    printf("\n");
}

// --- RTP packet parsing and logging ---
void debug_rtp(const uint8_t *pkt, size_t len, const char *side) {
    if (len < 12) {
        printf("[%s] RTP too short: len=%zu\n", side, len);
        return;
    }
    uint8_t v = pkt[0] >> 6; // get version from first byte by shifting right 6 bits
    uint8_t pt = pkt[1] & 0x7F; // get payload type from second byte by masking with 0x7F

    // ntohs funcation is used to convert network byte order to host byte order for 16-bit values
    // ntohl function is used for 32-bit values
    uint16_t seq = ntohs(*(const uint16_t*)(pkt + 2)); 
    uint32_t ts  = ntohl(*(const uint32_t*)(pkt + 4));
    uint32_t ssrc= ntohl(*(const uint32_t*)(pkt + 8));
    printf("[%s] RTP len=%zu V=%u PT=%u seq=%u ts=%u ssrc=0x%08x\n",
           side, len, v, pt, seq, ts, ssrc);

    // print first 12 bytes hex
    printf("[%s] data0..12:", side);
    for (size_t i = 0; i < 12; ++i) printf(" %02x", pkt[i]);
    printf("\n");
}

// --- Track RTP sequence numbers and inter-arrival times ---
void track_seq_and_time(const uint8_t *pkt, size_t len, const char *side) {
    if (len < 12) return;

    // Parse RTP sequence number
    uint16_t seq = ntohs(*(const uint16_t*)(pkt + 2));

    // Persistent state across calls
    static uint16_t last_seq = 0;
    static uint64_t last_ts_ms = 0;
    static int have_last_seq = 0;

    uint64_t t = now_ms();

    if (have_last_seq) {
        int delta = (int)(seq - last_seq);  // works fine for short deltas
        if (delta > 1) {
            printf("[%s] Sequence jump: last=%u now=%u (missed=%d)\n",
                   side, last_seq, seq, delta - 1);
        }
        printf("[%s] inter-arrival(ms) = %llu\n", side,
               (unsigned long long)(t - last_ts_ms));
    }

    last_seq = seq;
    last_ts_ms = t;
    have_last_seq = 1;
}

/**
 * @brief Get a human-readable name for a given NAL unit type.
 * NAL stands for Network Abstraction Layer in H.264 video streams.
 * @param nal_type The NAL unit type (0-31).
 * @return A string representing the NAL unit type.
 */
static const char* nal_name(int nal_type) {
    if (nal_type == 1) return "Non-IDR (slice)";
    if (nal_type == 5) return "IDR";
    if (nal_type == 6) return "SEI";
    if (nal_type == 7) return "SPS";
    if (nal_type == 8) return "PPS";
    if (nal_type == 28) return "FU-A";
    return "Other";
}

// --- Parse and log RTP payload details, especially for H.264 NAL units ---
void debug_rtp_payload_info(StreamState* stream, const uint8_t *pkt, size_t len, const char *side) {
    if (len < 12) { printf("[%s] RTP too short len=%zu\n", side, len); return; }
    uint16_t seq = ntohs(*(const uint16_t*)(pkt + 2));
    uint32_t ts = ntohl(*(const uint32_t*)(pkt + 4));
    uint8_t b1 = pkt[0];
    uint8_t b2 = pkt[1];
    int marker = (b2 & 0x80) ? 1 : 0;
    int pt = b2 & 0x7F;
    uint32_t ssrc = ntohl(*(const uint32_t*)(pkt + 8));

    // pointer to RTP payload
    const uint8_t *pl = pkt + 12;
    size_t plen = len - 12;
    if (plen == 0) {
        printf("[%s] seq=%u ts=%u PT=%d MARK=%d PLEN=0\n", side, seq, ts, pt, marker);
        return;
    }

    /**
     * memset(state, 0, sizeof(PlayerState)); writes zeros to every byte of the main PlayerState struct.
     * just before the reader threads start, the initial state for each stream is:
     * last_seq = 0, last_ts = 0, last_ssrc = 0, and is_first_packet = 1.
     */

    if (stream->is_first_packet) {
        // We only record the state and do not perform any checks.
        stream->is_first_packet = 0; // Set flag to false for all future packets
    }
    else {
        // Check for SSRC change
        if (ssrc != stream->last_ssrc) {
            printf("[%s][%s][SSRC change] last=%u now=%u\n",
                    side, stream->topic, stream->last_ssrc, ssrc);
        }

        // --- Detect loss / jump ---
        if (ssrc == stream->last_ssrc && (uint16_t)(seq - stream->last_seq) != 1) {
            int16_t delta = (int16_t)(seq - stream->last_seq);
            printf("[%s][%s][LOSS] Gap detected! Expected seq=%u, but got=%u. delta=%d\n",
                side, stream->topic, (uint16_t)(stream->last_seq + 1), seq, delta - 1);
        }

        // --- Timestamp delta analysis ---
        if (ssrc == stream->last_ssrc) {
            int32_t delta_ts = (int32_t)(ts - stream->last_ts);
            if (delta_ts != 0)
                printf("[%s][Timestamp] seq=%u ts=%u Δts=%d\n", side, seq, ts, delta_ts);
        }
}
    // Update the stream state for the next packet
    stream->last_seq = seq;
    stream->last_ts = ts;
    stream->last_ssrc = ssrc;

    // If the first byte of payload is start of NAL (AnnexB start codes are not in RTP),
    // payload[0] is NAL header when using RFC 6184 NALU payloads.
    uint8_t nal_header = pl[0];
    int nal_type = nal_header & 0x1F;

    // If it's a FU-A, we need to look at the second byte for S/E bits and original NAL type
    if (nal_type == 28 && plen >= 2) {
        // FU-A: second byte has S/E bits and original NAL type
        uint8_t fu_header = pl[1];
        int S = (fu_header & 0x80) != 0;
        int E = (fu_header & 0x40) != 0;
        int orig_type = fu_header & 0x1F;
        printf("[%s] seq=%u ts=%u PT=%d MARK=%d SSRC=%u PLEN=%zu FU-A orig=%d (%s) S=%d E=%d\n",
               side, seq, ts, pt, marker, ssrc, plen,
               orig_type, nal_name(orig_type), S, E);
    } 
    // --- Single NAL ---
    else {
        printf("[%s] seq=%u ts=%u PT=%d MARK=%d SSRC=%u PLEN=%zu NAL=%d (%s) first8:",
               side, seq, ts, pt, marker, ssrc, plen, nal_type, nal_name(nal_type));
        for (int i = 0; i < (plen > 8 ? 8 : plen); ++i)
            printf(" %02x", pl[i]);
        printf("\n");
    }

    // --- Frame boundary indicator ---
    if (marker)
        printf("[%s] ---- RTP Frame boundary (MARK=1) ----\n", side);
}
