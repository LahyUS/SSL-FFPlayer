/**
 * @file player.h
 * @author LahyUS
 * @date 2025-10-09
 * @brief Header file for the main player application.
 * This file declares the PlayerState structure and functions for initializing,
 * running, and cleaning up the player application that integrates OpenSSL,
 * FFmpeg, and SDL2.
 *
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */


#ifndef PLAYER_H
#define PLAYER_H

#include <SDL2/SDL.h> // For SDL_Window, SDL_Renderer, SDL_Texture, SDL_Thread
#include <libavformat/avformat.h> // For AVFormatContext
#include <libavcodec/avcodec.h> // For AVCodecContext
#include <libswscale/swscale.h> // For SwsContext
#include <openssl/ssl.h> // For SSL
#include <netinet/in.h> // For struct sockaddr_in
#include <libswresample/swresample.h> // ✨ For audio conversion
#include "AV_queue.h" // ✨ For PacketQueue

// ##############################################################################
// --- Define Constants ---
// ##############################################################################

#define READ_CHUNK_SIZE 4 * 1024 * 1024 
#define AUDIO_BUFFER_SIZE 192000
//#define PCM_RING_BYTES (48000 * 4) // ~1 second at 48k stereo 16-bit: tune as needed
#define PCM_RING_BYTES (8000 * 1 * 1 * 2) // 2 seconds for 8kHz mono 8-bit audio

// FFmpeg options
#define FFMPEG_AV_OPT_PROTOCOL_WHITELIST "file,udp,rtp"
#define FFMPEG_AV_OPT_PROBESIZE "5000000"
#define FFMPEG_AV_OPT_ANALYZEDURATION "7000000"
#define FFMPEG_AV_OPT_REORDER_QUEUE_SIZE "500"
#define FFMPEG_AV_OPT_FIFO_SIZE "50000"
#define FFMPEG_AV_OPT_OVERRUN_NONFATAL "1"
#define FFMPEG_AV_OPT_MAX_DELAY "2000"
#define FFMPEG_AV_OPT_BUFFER_SIZE "4194304"


// Define a custom SDL event to trigger a screen refresh
#define FF_REFRESH_EVENT (SDL_USEREVENT + 1)
#define FF_QUIT_EVENT (SDL_USEREVENT + 2)

#define MAX_CONNECTION_RETRIES 5

// --- ✨ State for a single media stream connection ---
typedef struct StreamState {
    const char* topic;
    int local_port;
    int quit_flag;

    // Networking
    int sock_fd;
    int forward_sock_fd;
    struct sockaddr_in forward_addr;
    SSL_CTX* ssl_ctx;
    SSL* ssl;

    // A/V Synchronization
    uint64_t forwarded_packets;
    uint64_t dropped_packets;
    uint16_t last_seq;
    uint32_t last_ssrc;
    uint32_t last_ts;

    int is_first_packet;

    // Threading
    int retry_connection_count;
    SDL_Thread* reader_thread;

} StreamState;

// Main application state structure
typedef struct PlayerState {
    StreamState video_stream;
    StreamState audio_stream;

    // ✨ Threading
    SDL_Thread* demux_thread;
    SDL_Thread* video_thread;
    int quit;

    // FFmpeg (shared)
    AVFormatContext* format_ctx;
    int video_stream_index;
    int audio_stream_index;

    // ✨ Packet Queues
    PacketQueue video_q;
    PacketQueue audio_q;

    // ✨ A/V Sync (Master Clock)
    double audio_clock; // PTS of the current audio frame
    AVRational audio_stream_time_base; // time_base of the audio stream
    AVRational video_stream_time_base; // time_base of the video stream

    // Video Decoding
    AVCodecContext* video_codec_ctx;
    AVFrame* frame;
    AVFrame* frame_yuv;
    struct SwsContext* sws_ctx;
    uint8_t* video_out_buffer;

    // Audio Decoding
    AVCodecContext* audio_codec_ctx;
    AVFrame* audio_frame;
    struct SwrContext* swr_ctx;
    uint8_t audio_buf[(AUDIO_BUFFER_SIZE * 3) / 2]; // Buffer for resampled audio
    unsigned int audio_buf_size;
    unsigned int audio_buf_index;

    // lightweight audio callback that memcpy() from the ring buffer
    uint8_t *pcm_ringbuf;
    int pcm_ring_size;
    int pcm_ring_write_pos;
    int pcm_ring_read_pos;
    SDL_mutex *pcm_mutex;
    SDL_Thread* audio_decode_frame_tid;

    // SDL (shared)
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    int texture_width;
    int texture_height;
    SDL_AudioDeviceID audio_dev;

} PlayerState;

/**
 * @brief Initializes the PlayerState and all associated subsystems.
 * @param state A pointer to the PlayerState struct to initialize.
 * @param hostname The server hostname/IP.
 * @param port The server port.
 * @param cert_file Path to the client's certificate file (.crt).
 * @param key_file Path to the client's private key file (.key).
 * @return 0 on success, -1 on failure.
 */
int player_init(PlayerState* state, const char* hostname, int port, const char* cert_file, const char* key_file, const char* ca_file, const char* sdp_file);
/**
 * @brief Starts the main application loop and decoding thread.
 * @param state A pointer to the initialized PlayerState struct.
 */
void player_run(PlayerState* state);

/**
 * @brief Cleans up all resources allocated by the player.
 * /@param state A pointer to the PlayerState struct.
 */
void player_cleanup(PlayerState* state);

#endif // PLAYER_H