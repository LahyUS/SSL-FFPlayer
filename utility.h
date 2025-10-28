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

// --- Enhanced packet logging function ---
void log_packet(const char* prefix, const uint8_t *data, int len);

void hexdump(const uint8_t *p, size_t n);

// --- RTP packet parsing and logging ---
void debug_rtp(const uint8_t *pkt, size_t len, const char *side);

// --- Track RTP sequence numbers and inter-arrival times ---
void track_seq_and_time(const uint8_t *pkt, size_t len, const char *side);

// --- Parse and log RTP payload details, especially for H.264 NAL units ---
void debug_rtp_payload_info(StreamState* stream, const uint8_t *pkt, size_t len, const char *side);
