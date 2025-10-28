/**
 * @file player.c
 * @author LahyUS
 * @date 2025-10-09
 * @brief Implementation of the core media player logic using FFmpeg and SDL2.
 * 
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#include "player.h"
#include "net.h"
#include <libavutil/imgutils.h>
#include <string.h>
#include <errno.h>
#include <libavutil/base64.h>
#include <stdlib.h> 
#include <sys/socket.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdint.h>
#include <arpa/inet.h>
#include "utility.h"
#include "AV_queue.h"
#include "media_thread.h"

// ##############################################################################
// --- Player Initialization & Main Loop ---
// ##############################################################################

/**
 * @brief Renders the latest video frame. This MUST be called from the main thread.
 */
static void video_refresh(PlayerState *state) {
    //printf("[DEBUG] video_refresh render frame called.\n");
    // Check if texture needs to be created or recreated (e.g., first frame, resolution change)
    if (!state->texture || 
        state->texture_width != state->video_codec_ctx->width || 
        state->texture_height != state->video_codec_ctx->height) {
        
        if (state->texture) {
            SDL_DestroyTexture(state->texture);
        }

        state->texture = SDL_CreateTexture(state->renderer,
                                           SDL_PIXELFORMAT_IYUV,
                                           SDL_TEXTUREACCESS_STREAMING,
                                           state->video_codec_ctx->width,
                                           state->video_codec_ctx->height);
        if (!state->texture) {
            fprintf(stderr, "Failed to create texture: %s\n", SDL_GetError());
            return;
        }
        // Store the dimensions of the created texture
        state->texture_width = state->video_codec_ctx->width;
        state->texture_height = state->video_codec_ctx->height;
    }
    
    // The video thread has decoded the frame into frame_yuv
    SDL_UpdateYUVTexture(state->texture, NULL,
                         state->frame_yuv->data[0], state->frame_yuv->linesize[0],
                         state->frame_yuv->data[1], state->frame_yuv->linesize[1],
                         state->frame_yuv->data[2], state->frame_yuv->linesize[2]);

    SDL_RenderClear(state->renderer);
    SDL_RenderCopy(state->renderer, state->texture, NULL, NULL);
    SDL_RenderPresent(state->renderer);
    //printf("[DEBUG] video_refresh render frame completed.\n");
}

/**
 * @brief Initializes a single StreamState: creates UDP socket, DTLS handshake,
 * subscribes to topic, starts reader thread. 
 * Then creates local UDP forwarding socket with optional buffering.
 * @return 0 on success, negative error code on failure.
 */
static int init_single_stream(StreamState* stream, const char* hostname, int port, 
    const char* cert_file, const char* key_file, const char* ca_file) {
    printf("\n--- Initializing stream for topic '%s' ---\n", stream->topic);
    
    // 1. Create and configure DTLS connection
    printf("\n--- Network and DTLS Setup ---\n");

    // Step 1.1: Create the main socket using our generic function
    struct sockaddr_in server_addr;
    if (net_create_udp_socket(&stream->sock_fd, &server_addr, hostname, port) != 0) {
        fprintf(stderr, "Failed to create incoming UDP socket.\n");
        return -1;
    }
    printf("UDP incoming socket created successfully (fd: %d).\n", stream->sock_fd);

    // Step 1.2: Apply the special configurations for this internet-facing socket
    if (net_configure_socket(stream->sock_fd, "incoming") != 0) {
        fprintf(stderr, "Failed to configure incoming UDP socket.\n");
        return -1;
    }
    printf("Configured incoming UDP socket (fd: %d).\n", stream->sock_fd);
    
    // Step 1.3: "Connect" the socket to set the default destination for SSL
    if (connect(stream->sock_fd, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("connect() failed for main UDP socket");
        return -1;
    }
    printf("UDP incomming socket created successfully (fd: %d).\n", stream->sock_fd);

    stream->ssl_ctx = net_init_ssl_ctx(cert_file, key_file, ca_file);
    if (!stream->ssl_ctx) return -1;
    printf("DTLS context created successfully.\n");

    stream->ssl = net_connect_ssl(stream->ssl_ctx, stream->sock_fd);
    if (!stream->ssl) return -1;
    printf("DTLS Handshake successful.\n");

    // 2. Subscribe to topic
    int topic_len = strlen(stream->topic);
    if (SSL_write(stream->ssl, stream->topic, topic_len) <= 0) {
        fprintf(stderr, "Failed to subscribe to topic '%s'\n", stream->topic);
        return -1;
    }
    printf("Subscribed to topic '%s'\n", stream->topic);
    printf("\n--- Network and DTLS Setup Complete ---\n");

    // 3. Create local forwarding socket
    printf("\n--- Setting up local UDP forwarding socket ---\n");
    if (net_create_udp_socket(&stream->forward_sock_fd, &stream->forward_addr, FFMPEG_LISTEN_IP, stream->local_port) != 0) {
        fprintf(stderr, "Failed to create forwarding socket for port %d\n", stream->local_port);
        return -1;
    }
    printf("Local UDP forwarding socket created for FFmpeg at port '%d'.\n", stream->local_port);

    // Optional: set specific options if needed for this local socket
    if (net_configure_socket(stream->forward_sock_fd, "forwarding") != 0) {
        fprintf(stderr, "Failed to configure forwarding UDP socket.\n");
        return -1;
    }

    // 4. Start reader thread
    char thread_name[32];
    stream->retry_connection_count = MAX_CONNECTION_RETRIES;
    snprintf(thread_name, sizeof(thread_name), "reader_%s", stream->topic);
    stream->reader_thread = SDL_CreateThread(stream_reader_thread, thread_name, stream);
    if (stream->reader_thread) {
        SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
        printf("Set DTLS reader thread priority to HIGH.\n");
    } else {
        fprintf(stderr, "Failed to create reader thread for topic '%s'\n", stream->topic);
        return -1;
    }

    printf("--- Stream initialization for topic '%s' completed successfully ---\n", stream->topic);
    return 0; // Success
}

/**
 * @brief Initializes all player subsystems: network, DTLS, FFmpeg, SDL2.
 * This includes setting up a UDP socket, performing a DTLS handshake,
 * subscribing to the specified topic, starting the DTLS reader thread,
 * and initializing FFmpeg to read from a local UDP port.
 * @param state Pointer to PlayerState structure to initialize.
 * @param hostname Server hostname or IP address.
 * @param port Server port number.
 * @param cert_file Path to client certificate file.
 * @param key_file Path to client private key file.
 * @param ca_file Path to CA certificate file for server verification.
 * @param sdp_file Path to SDP file describing the media stream.
 * @return 0 on success, negative error code on failure.
 */
int player_init(PlayerState* state, const char* hostname, int port, 
    const char* cert_file, const char* key_file, const char* ca_file, 
    const char* sdp_file) {

    printf("\n\n--- Initializing Player ---\n");

    int result = 0;
    memset(state, 0, sizeof(PlayerState));
    state->video_stream.topic = SERVER_STREAM_VIDEO_TOPIC;
    state->video_stream.local_port = FFMPEG_VIDEO_LISTEN_PORT;
    state->video_stream.is_first_packet = 1;

    state->audio_stream.topic = SERVER_STREAM_AUDIO_TOPIC;
    state->audio_stream.local_port = FFMPEG_AUDIO_LISTEN_PORT;
    state->audio_stream.is_first_packet = 1;

    // --- 1. Initialize both stream connections ---
    if (init_single_stream(&state->video_stream, hostname, port, cert_file, key_file, ca_file) != 0) return -1;
    if (init_single_stream(&state->audio_stream, hostname, port, cert_file, key_file, ca_file) != 0) return -1;

    // --- 2. Initialize FFmpeg to read from the local UDP port ---
    // --- FFmpeg now handles both video and audio streams from the SDP ---
    av_log_set_level(AV_LOG_DEBUG);
    AVDictionary* options = NULL;

    /**
     * This is a security feature that restricts which network protocols 
     * FFmpeg is allowed to use when opening a source.
     */
    av_dict_set(&options, "protocol_whitelist", FFMPEG_AV_OPT_PROTOCOL_WHITELIST, 0);
    /**
     * This sets how many bytes of data FFmpeg should analyze 
     * to guess the format and properties of the stream. Y
     */
    av_dict_set(&options, "probesize", FFMPEG_AV_OPT_PROBESIZE, 0);
    /**
     * This option tells FFmpeg the maximum time (in microseconds) 
     * it should spend analyzing the stream to gather information, 
     * such as finding all the audio/video streams.
     */
    av_dict_set(&options, "analyzeduration", FFMPEG_AV_OPT_ANALYZEDURATION, 0);

    // No buffering, process packets immediately. Crucial for low-latency.
    //av_dict_set(&options, "fflags", "nobuffer", 0);

    // Increase the RTP reorder queue size to handle more out-of-order packets.
    av_dict_set(&options, "reorder_queue_size", FFMPEG_AV_OPT_REORDER_QUEUE_SIZE, 0);

    /**
     * ✨ TUNE FFMPEG'S INTERNAL BUFFERS
     * Increase the internal RTP packet queue size (number of packets).
     * This helps smooth out network jitter. 50000 is a generous value.
     */
    av_dict_set(&options, "fifo_size", FFMPEG_AV_OPT_FIFO_SIZE, 0);
    // Treat internal buffer overruns as a non-fatal error, preventing crashes.
    av_dict_set(&options, "overrun_nonfatal", FFMPEG_AV_OPT_OVERRUN_NONFATAL, 0);
    // Increase the max delay to 700ms to tolerate more network jitter
    av_dict_set(&options, "max_delay", FFMPEG_AV_OPT_MAX_DELAY, 0);

    // ✨ Request a larger buffer for FFmpeg's internal UDP listeners.
    av_dict_set(&options, "buffer_size", FFMPEG_AV_OPT_BUFFER_SIZE, 0); // 4MB in bytes

    // --- 💡 FIX: Explicitly find and use the SDP input format ---
    AVInputFormat *sdp_format = av_find_input_format("sdp");
    if (!sdp_format) {
        fprintf(stderr, "Could not find SDP input format.\n");
        goto fail;
    }

    /**
     * Let FFmpeg open the SDP file and listen on the described RTP port.
     * It will block here until the first few RTP packets arrive on 127.0.0.1:5004
     * from our reader thread.
     */
     printf("FFmpeg is opening %s and waiting for stream...\n", sdp_file);
    if (avformat_open_input(&state->format_ctx, sdp_file, sdp_format, &options) != 0) {
        fprintf(stderr, "avformat_open_input failed. Is the stream running?\n");
        goto fail;
    }
    printf("FFmpeg context opened successfully via SDP.\n");
    
    // --- 3. Probe Stream Info ---
    printf("Finding stream info...\n");
    if (avformat_find_stream_info(state->format_ctx, NULL) < 0) {
        printf("Could not find stream information.\n");
        goto fail;
    }
    printf("Found media stream info!\n");
    av_dump_format(state->format_ctx, 0, sdp_file, 0);

    // --- 4. Find Media Stream and Codec ---
    printf("\n--- Media Stream Initialization ---\n");

    // --- 4.1 Video Stream Setup ---
    printf("\nSetting up VIDEO stream...\n");
    state->video_stream_index = av_find_best_stream(state->format_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (state->video_stream_index < 0) {
        fprintf(stderr, "No video stream found\n");
        goto fail;
    }

    printf("Video stream index: %d\n", state->video_stream_index);
    AVStream* video_stream = state->format_ctx->streams[state->video_stream_index];
    state->video_stream_time_base = video_stream->time_base;
    printf("Video codec ID: %d\n", video_stream->codecpar->codec_id);
    const AVCodec* video_codec = avcodec_find_decoder(video_stream->codecpar->codec_id);
    if (!video_codec) {
        fprintf(stderr, "Unsupported this video codec!\n");
        goto fail;
    }

    printf("Found video codec: %s\n", video_codec->long_name);
    state->video_codec_ctx = avcodec_alloc_context3(video_codec);
    avcodec_parameters_to_context(state->video_codec_ctx, video_stream->codecpar);
    if (avcodec_open2(state->video_codec_ctx, video_codec, NULL) < 0) {
        fprintf(stderr, "Failed to open video codec\n");
        goto fail;
    }
    printf("Video codec opened successfully.\n");

    // --- 4.2 Audio Stream Setup ---
    printf("\nSetting up AUDIO stream...\n");
    state->audio_stream_index = av_find_best_stream(state->format_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (state->audio_stream_index < 0) {
        fprintf(stderr, "No audio stream found\n");
        return -1;
    }
    printf("Audio stream index: %d\n", state->audio_stream_index);
    AVStream* audio_stream = state->format_ctx->streams[state->audio_stream_index];
    state->audio_stream_time_base = audio_stream->time_base;
    printf("Audio codec ID: %d\n", audio_stream->codecpar->codec_id);
    const AVCodec* audio_codec = avcodec_find_decoder(audio_stream->codecpar->codec_id);
    if (!audio_codec) {
        fprintf(stderr, "Unsupported this audio codec!\n");
        goto fail;
    }

    printf("Found audio codec: %s\n", audio_codec->long_name);
    state->audio_codec_ctx = avcodec_alloc_context3(audio_codec);
    avcodec_parameters_to_context(state->audio_codec_ctx, audio_stream->codecpar);
    if (avcodec_open2(state->audio_codec_ctx, audio_codec, NULL) < 0) {
        fprintf(stderr, "Failed to open audio codec\n");
        goto fail;
    }
    printf("Audio codec opened successfully.\n");
    printf("\n--- Media Stream Initialization Complete ---\n");

    // --- 5. SDL Initialization and Frame Buffer Setup ---
    printf("\n--- SDL Initialization and Frame Buffer Setup ---\n");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
        fprintf(stderr, "Could not initialize SDL - %s\n", SDL_GetError());
        goto fail;
    }
    printf("SDL initialized successfully.\n");

    // Create the SDL window.
    printf("Creating SDL window...\n");
    state->window = SDL_CreateWindow("SSL-FFPlayer", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                     state->video_codec_ctx->width, state->video_codec_ctx->height, SDL_WINDOW_SHOWN);
    if (!state->window) {
        fprintf(stderr, "SDL: could not create window - exiting\n");
        goto fail;
    }
    printf("SDL window created successfully.\n");

    printf("Creating SDL renderer...\n");
    state->renderer = SDL_CreateRenderer(state->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!state->renderer) {
        fprintf(stderr, "SDL: could not create renderer - exiting\n");
        goto fail;
    }
    printf("SDL renderer created successfully.\n");
    
    // Create a texture to hold the video frame.
    // We use YV12 as it's a common planar YUV format that FFmpeg can easily convert to.
    state->texture = SDL_CreateTexture(state->renderer, SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING,
                                       state->video_codec_ctx->width, state->video_codec_ctx->height);

    // Initialize the scaler context for converting frames to our texture format.
    state->sws_ctx = sws_getContext(state->video_codec_ctx->width, state->video_codec_ctx->height, state->video_codec_ctx->pix_fmt,
                                    state->video_codec_ctx->width, state->video_codec_ctx->height, AV_PIX_FMT_YUV420P,
                                    SWS_FAST_BILINEAR, NULL, NULL, NULL);

    state->frame = av_frame_alloc();
    state->frame_yuv = av_frame_alloc();
    state->video_out_buffer = (uint8_t*)av_malloc(av_image_get_buffer_size(AV_PIX_FMT_YUV420P, state->video_codec_ctx->width, state->video_codec_ctx->height, 1));
    av_image_fill_arrays(state->frame_yuv->data, state->frame_yuv->linesize, state->video_out_buffer, AV_PIX_FMT_YUV420P, state->video_codec_ctx->width, state->video_codec_ctx->height, 1);
    printf("SDL window, renderer, and texture created.\n");

    // --- ✨ 6: SDL Audio Device Setup ---
    printf("\n--- SDL Audio Device Setup ---\n");
    packet_queue_init(&state->audio_q); // ✨ Initialize the queue
    SDL_AudioSpec wanted_spec, have_spec;
    memset(&wanted_spec, 0, sizeof(wanted_spec)); // <-- ensure no uninitialized fields
    memset(&have_spec, 0, sizeof(have_spec));
    wanted_spec.freq = state->audio_codec_ctx->sample_rate;
    wanted_spec.format = AUDIO_S16SYS;
    wanted_spec.channels = state->audio_codec_ctx->channels;
    wanted_spec.silence = 0;
    wanted_spec.samples = 1024;
    wanted_spec.callback = audio_callback;  
    wanted_spec.userdata = state;

    // Init ring buffer for lightweight audio callback
    state->pcm_ring_size = PCM_RING_BYTES;
    state->pcm_ringbuf = av_malloc(state->pcm_ring_size);
    state->pcm_ring_write_pos = state->pcm_ring_read_pos = 0;
    state->pcm_mutex = SDL_CreateMutex();

    
    printf("[DEBUG] state->audio_dev runs SDL_OpenAudioDevice ...\n");
    /**
     * SDL_OpenAudioDevice opens the audio device and runs the audio callback in a separate thread.
     * The "Pull": This call instructs SDL to create its own dedicated audio thread. 
     * Whenever the computer's sound card needs more data, 
     * this high-priority SDL thread automatically calls the audio_callback function 
     * and says, "I need more audio now!" 
     * The callback then decodes a packet from the queue and provides the data.
     */
    state->audio_dev = SDL_OpenAudioDevice(NULL, 0, &wanted_spec, &have_spec, 0);

    printf("[DEBUG] state->audio_dev init...\n");
    if (state->audio_dev == 0) {
        fprintf(stderr, "Failed to open audio device: %s\n", SDL_GetError());
        goto fail;
    }
    printf("SDL audio device opened successfully.\n");

    // --- Audio Resampler Setup ---
    state->audio_frame = av_frame_alloc();
    state->swr_ctx = swr_alloc_set_opts(NULL,
        av_get_default_channel_layout(wanted_spec.channels), AV_SAMPLE_FMT_S16, wanted_spec.freq,
        av_get_default_channel_layout(state->audio_codec_ctx->channels), state->audio_codec_ctx->sample_fmt, state->audio_codec_ctx->sample_rate,
        0, NULL);
    swr_init(state->swr_ctx);
    printf("SDL audio device started.\n");

    printf("\n\n--- Player Initialization Complete ---\n\n");

    // --- Success ---
    goto cleanup;

fail:
    printf("Initialization failed. Cleaning up...\n");
    player_cleanup(state);
    result = -1;

cleanup:
    printf("Cleaning up temporary resources...\n");
    av_dict_free(&options);
    return result;
}

/**
 * @brief ✨ Starts media threads and runs the main UI event loop.
 */
void player_run(PlayerState* state) {
    printf("\n--- Starting Player Threads ---\n");

    // --- Create demux and video threads ---
    state->video_thread = SDL_CreateThread(video_thread, "video_thread", state);
    if (state->video_thread) {
        SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
        printf("Set video thread priority to HIGH.\n");
    } else {
        fprintf(stderr, "Failed to create video thread\n");
        state->quit = 1;
        return;
    }

    // after initializing codecs, queues, and audio device:
    state->audio_decode_frame_tid = SDL_CreateThread(audio_decode_thread, "audio_decode_thread", state);
    if (!state->audio_decode_frame_tid) {
        fprintf(stderr, "Failed to create audio decode thread: %s\n", SDL_GetError());
        return;
    }

    state->demux_thread = SDL_CreateThread(demux_thread, "demux_thread", state);
    if (state->demux_thread) {
        SDL_SetThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
        printf("Set demux thread priority to NORMAL.\n");
    } else {
        fprintf(stderr, "Failed to create demux thread\n");
        state->quit = 1;
        return;
    }
    
    // --- Start audio playback ---
    SDL_PauseAudioDevice(state->audio_dev, 0);

    // --- Main UI Event Loop ---
    SDL_Event event;
    while (!state->quit) {
        SDL_WaitEvent(&event);
        switch (event.type) {
            case FF_REFRESH_EVENT:
                video_refresh(state);
                break;
            case SDL_QUIT:
            case FF_QUIT_EVENT:
                state->quit = 1;
                break;
            default:
                break;
        }
    }
    printf("\n--- Exiting Main Player Loop ---\n");
}

/**
 * @brief Cleans up all allocated resources in reverse order of initialization.
 */
void player_cleanup(PlayerState* state) {
    printf("\n--- Starting Player Cleanup ---\n");

    // 1. Signal all threads to quit
    state->quit = 1;
    state->video_stream.quit_flag = 1;
    state->audio_stream.quit_flag = 1;
    printf("[DEBUG] Signaled all threads to quit...\n");

    // 2. Abort packet queues to unblock waiting threads
    packet_queue_abort(&state->audio_q);
    packet_queue_abort(&state->video_q);

    // 3. Wait for threads to finish
    if (state->demux_thread) SDL_WaitThread(state->demux_thread, NULL);
    if (state->video_thread) SDL_WaitThread(state->video_thread, NULL);
    if (state->audio_decode_frame_tid) SDL_WaitThread(state->audio_decode_frame_tid, NULL);
    printf("[DEBUG] Media threads have exited...\n");

    // 4. Close sockets to unblock reader threads
    if(state->video_stream.sock_fd >= 0) close(state->video_stream.sock_fd);
    if(state->audio_stream.sock_fd >= 0) close(state->audio_stream.sock_fd);
    if(state->video_stream.forward_sock_fd >= 0) close(state->video_stream.forward_sock_fd);
    if(state->audio_stream.forward_sock_fd >= 0) close(state->audio_stream.forward_sock_fd);
    printf("[DEBUG] Closed all sockets to signal reader threads to exit...\n");

    // 5. Wait for network reader threads to exit
    if(state->video_stream.reader_thread) SDL_WaitThread(state->video_stream.reader_thread, NULL);
    if(state->audio_stream.reader_thread) SDL_WaitThread(state->audio_stream.reader_thread, NULL);
    printf("[DEBUG]  Reader threads have exited...\n");
    
    // 6. Flush any queued audio packets to advoid memory leaks
    packet_queue_flush(&state->audio_q);
    packet_queue_flush(&state->video_q);
    printf("[DEBUG] Flushed audio and video packet queues...\n");

    // 7. Clean up SSL contexts
    if (state->video_stream.ssl) { SSL_shutdown(state->video_stream.ssl); SSL_free(state->video_stream.ssl); }
    if (state->video_stream.ssl_ctx) SSL_CTX_free(state->video_stream.ssl_ctx);
    if (state->audio_stream.ssl) { SSL_shutdown(state->audio_stream.ssl); SSL_free(state->audio_stream.ssl); }
    if (state->audio_stream.ssl_ctx) SSL_CTX_free(state->audio_stream.ssl_ctx);
    printf("[DEBUG] Cleaned up DTLS/SSL contexts...\n");

    // 8. FFmpeg cleanup
    if (state->format_ctx) avformat_close_input(&state->format_ctx);
    if (state->video_codec_ctx) avcodec_free_context(&state->video_codec_ctx);
    if (state->audio_codec_ctx) avcodec_free_context(&state->audio_codec_ctx);
    if (state->frame) av_frame_free(&state->frame);
    if (state->frame_yuv) av_frame_free(&state->frame_yuv);
    if (state->audio_frame) av_frame_free(&state->audio_frame);
    if (state->sws_ctx) sws_freeContext(state->sws_ctx);
    if (state->swr_ctx) swr_free(&state->swr_ctx);
    av_free(state->video_out_buffer);
    // Note: audio_buf is managed by av_samples_alloc and freed in the loop, or points to NULL
     printf("[DEBUG] Cleaned up FFmpeg resources...\n");

    // 9. SDL cleanup
    if (state->audio_dev > 0) SDL_CloseAudioDevice(state->audio_dev);
    if (state->texture) SDL_DestroyTexture(state->texture);
    if (state->renderer) SDL_DestroyRenderer(state->renderer);
    if (state->window) SDL_DestroyWindow(state->window);
    SDL_Quit();
    printf("[DEBUG] Cleaned up SDL resources...\n");

    printf("\n--- Player Cleanup Complete ---\n");
}