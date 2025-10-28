/**
 * @file media_thread.h
 * @author LahyUS
 * @date 2025-10-09
 * @brief Header file for the media thread handling functions.
 *
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#ifndef MEDIA_THREAD_H
#define MEDIA_THREAD_h

#include "player.h"

// ##############################################################################
// --- Thread Handling Functions ---
// ##############################################################################
/**
 * @brief This function now decodes packets from the queue and fills the audio buffer.
 * @param state The player state.
 * @param audio_buf The buffer to fill with decoded audio data.
 * @return The number of bytes decoded and filled into audio_buf, or -1 on error.
 */
//int audio_decode_frame(PlayerState* state, uint8_t* audio_buf);
// PCM (Pulse-Code Modulation) is the raw, uncompressed digital representation of an analog audio signal.
int decode_packet_to_pcm(PlayerState* state, AVPacket* pkt, uint8_t* audio_buf, size_t audio_buf_size);

int audio_decode_thread(void *arg);
/**
 * @brief SDL audio callback function to provide audio data to the audio device.
 * @param userdata Pointer to PlayerState.
 * @param stream The audio buffer to fill.
 * @param len The length of the audio buffer.
 */
void audio_callback(void* userdata, Uint8* stream, int len);
/**
 * @brief ✨ Video decoding and rendering thread.
 * Pulls packets from the video queue, decodes them, and schedules rendering based on PTS.
 */
int video_thread(void *arg);
/**
 * @brief ✨ Demuxing thread. Reads packets from the stream and enqueues them.
 */
int demux_thread(void *arg);

/**
 * @brief Reads raw RTP packets from the DTLS stream and forwards them.
 *
 * This function handles streams from servers that send one RTP packet per
 * DTLS record, without any custom framing headers.
 */
int stream_reader_thread(void* arg);


#endif // MEDIA_THREAD_H