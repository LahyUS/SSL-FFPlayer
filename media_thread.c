/**
 * @file media_thread.h
 * @author LahyUS
 * @date 2025-10-09
 * @brief Implementation file for the media thread handling functions.
 *
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#include "media_thread.h"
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
int decode_packet_to_pcm(PlayerState* state, AVPacket* pkt, uint8_t* audio_buf, size_t audio_buf_size) {
    //printf("[DEBUG] decode_packet_to_pcm called.\n");

    int ret;
    int out_size = 0;
    int got_frame = 0;

    // Send packet to decoder
    ret = avcodec_send_packet(state->audio_codec_ctx, pkt);
    if (ret < 0) {
        printf("[DEBUG] decode_packet_to_pcm send packet failed.\n");
        return -1;
    }

    // Try to receive frames produced by that packet
    while (ret >= 0) {
        ret = avcodec_receive_frame(state->audio_codec_ctx, state->audio_frame);

        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            printf("[DEBUG] decode_packet_to_pcm no more frames to receive.\n");
            break;
        } else if (ret < 0) {
            printf("[DEBUG] decode_packet_to_pcm receive frame failed.\n");
            return -1;
        }

        got_frame = 1;
        // Resample into the provided buffer
        int dst_nb_samples = av_rescale_rnd(swr_get_delay(state->swr_ctx, state->audio_codec_ctx->sample_rate) + 
                                                            state->audio_frame->nb_samples,
                                            state->audio_codec_ctx->sample_rate, 
                                            state->audio_codec_ctx->sample_rate, 
                                            AV_ROUND_UP);

        int max_dst_samples = AUDIO_BUFFER_SIZE / (state->audio_codec_ctx->channels * av_get_bytes_per_sample(AV_SAMPLE_FMT_S16));
        if (dst_nb_samples > max_dst_samples) dst_nb_samples = max_dst_samples;

        // perform conversion
        int converted = swr_convert(state->swr_ctx, 
                                    &audio_buf, 
                                    dst_nb_samples,
                                    (const uint8_t**)state->audio_frame->data, 
                                    state->audio_frame->nb_samples);
        if (converted < 0) {
            printf("[DEBUG] decode_packet_to_pcm resampled audio data failed.\n");
            return -1;
        }
        out_size = converted * state->audio_codec_ctx->channels * av_get_bytes_per_sample(AV_SAMPLE_FMT_S16);

        // ✨ UPDATE THE AUDIO CLOCK
        if (state->audio_frame->pts != AV_NOPTS_VALUE) {
            state->audio_clock = av_q2d(state->audio_stream_time_base) * state->audio_frame->pts;
            printf("[DEBUG] state->audio_clock: %0.5f\n", state->audio_clock);
        }

        // We return only the first decoded/resampled chunk (audio callback will call again)
        break;
    }

    if (!got_frame) {
        printf("[DEBUG] decode_packet_to_pcm exits without data.\n");
        return -1;
    }

    //printf("[DEBUG] decode_packet_to_pcm exits.\n");
    return out_size;
}

int audio_decode_thread(void *arg) {
    PlayerState *state = (PlayerState*)arg;
    AVPacket pkt;
    av_init_packet(&pkt);

    uint8_t local_pcm[AUDIO_BUFFER_SIZE];

    // ✨ Define a threshold to prevent over-buffering. 
    // Let's use half of the ring buffer's total size.
    const int AUDIO_BUFFER_THRESHOLD = state->pcm_ring_size / 2;
    // state->pcm_ring_size = (8000 * 1 * 1 * 2) 

    while (!state->quit) {
        // ✨ --- START: Pacing Fix --- ✨
        // Check how much data is in the buffer before getting a new packet.
        SDL_LockMutex(state->pcm_mutex);
        int buffered_bytes = state->pcm_ring_write_pos - state->pcm_ring_read_pos;
        SDL_UnlockMutex(state->pcm_mutex);

        // If the buffer is more than half full, wait a moment.
        if (buffered_bytes > AUDIO_BUFFER_THRESHOLD) {
            SDL_Delay(10); // Wait 10 milliseconds
            continue;      // Re-check the buffer size in the next loop iteration
        }
        // ✨ --- END: Pacing Fix --- ✨
        
        int ret = packet_queue_get(&state->audio_q, &pkt, 1); // blocking ok here
        if (ret <= 0) {
            // quit or error
            av_packet_unref(&pkt);
            continue;
        }

        int decoded_bytes = decode_packet_to_pcm(state, &pkt, local_pcm, sizeof(local_pcm));
        av_packet_unref(&pkt);

        if (decoded_bytes > 0) {
            SDL_LockMutex(state->pcm_mutex);
            // write into ring buffer (wrap)
            int space = state->pcm_ring_size - (state->pcm_ring_write_pos - state->pcm_ring_read_pos);
            if (space <= 0) {
                // buffer full: drop oldest data (advance read_pos)
                state->pcm_ring_read_pos = (state->pcm_ring_read_pos + decoded_bytes) % state->pcm_ring_size;
            }
            int wpos = state->pcm_ring_write_pos % state->pcm_ring_size;
            int first = state->pcm_ring_size - wpos;
            if (first >= decoded_bytes) {
                memcpy(state->pcm_ringbuf + wpos, local_pcm, decoded_bytes);
            } else {
                memcpy(state->pcm_ringbuf + wpos, local_pcm, first);
                memcpy(state->pcm_ringbuf, local_pcm + first, decoded_bytes - first);
            }
            state->pcm_ring_write_pos += decoded_bytes;
            SDL_UnlockMutex(state->pcm_mutex);
        }
    }
    return 0;
}

/**
 * @brief SDL audio callback function to provide audio data to the audio device.
 * @param userdata Pointer to PlayerState.
 * @param stream The audio buffer to fill.
 * @param len The length of the audio buffer.
 */
void audio_callback(void* userdata, Uint8* stream, int len) {
    PlayerState *state = (PlayerState *)userdata;
    memset(stream, 0, len); // default to silence

    SDL_LockMutex(state->pcm_mutex);
    int available = state->pcm_ring_write_pos - state->pcm_ring_read_pos;
    if (available > 0) {
        if (available > len) available = len;
        int rpos = state->pcm_ring_read_pos % state->pcm_ring_size;
        int first = state->pcm_ring_size - rpos;
        if (first >= available) {
            memcpy(stream, state->pcm_ringbuf + rpos, available);
        } else {
            memcpy(stream, state->pcm_ringbuf + rpos, first);
            memcpy(stream + first, state->pcm_ringbuf, available - first);
        }
        state->pcm_ring_read_pos += available;
    }
    SDL_UnlockMutex(state->pcm_mutex);
}


/**
 * @brief ✨ Video decoding and rendering thread.
 * Pulls packets from the video queue, decodes them, and schedules rendering based on PTS.
 */
int video_thread(void *arg) {
    SDL_Event event;
    PlayerState *state = (PlayerState *)arg;
    AVPacket pkt;
    AVFrame *frame = av_frame_alloc();
    double pts;
    double delay;

    // ✨ --- START: A/V Sync Fix --- ✨
    // Calculate audio bytes per second to know how much time is in the buffer.
    // This assumes the output format is S16, which is 2 bytes per sample.
    int bytes_per_second = state->audio_codec_ctx->sample_rate * state->audio_codec_ctx->channels * av_get_bytes_per_sample(AV_SAMPLE_FMT_S16);
    // ✨ --- END: A/V Sync Fix --- ✨

    while (packet_queue_get(&state->video_q, &pkt, 1) > 0) {
        if (state->quit) break;

        // Send the compressed packet to the decoder
        if (avcodec_send_packet(state->video_codec_ctx, &pkt) == 0) {
            // Receive the uncompressed frame from the decoder
            while (avcodec_receive_frame(state->video_codec_ctx, frame) == 0) {
                if (state->quit) break;

                // printf("[DECODE] got frame pts=%lld pict_type=%c size=%dx%d fmt=%d\n",
                //         (long long)frame->pts,
                //         av_get_picture_type_char(frame->pict_type),
                //         frame->width, frame->height, frame->format);
                
                // =====================================================================

                // Get the presentation timestamp (PTS) in seconds
                // if (frame->pts != AV_NOPTS_VALUE) {
                //     pts = av_q2d(state->video_stream_time_base) * frame->pts;
                // } else {
                //     pts = 0; // Or handle as an error
                // }

                // printf("[DECODE] pts: %0.5f\n", pts);
                // printf("[DECODE] state->audio_clock: %0.5f\n", state->audio_clock);

                // // --- A/V Sync Logic ---
                // delay = pts - state->audio_clock;
                // printf("[DECODE] delay: %0.5f\n", delay);

                // if (abs(delay > 0.01)) { // Only delay if video is significantly ahead
                //     printf("[DECODE] video_thread delays for %0.5f\n", delay);
                //     av_usleep((long)(delay * 1000000.0));
                // }

                double pts_seconds = 0.0;
                if (frame->pts != AV_NOPTS_VALUE) {
                    pts_seconds = frame->pts * av_q2d(state->video_stream_time_base);
                } else {
                    // fallback: use best_effort_timestamp
                    pts_seconds = av_frame_get_best_effort_timestamp(frame) * av_q2d(state->video_stream_time_base);
                }

                // ✨ --- START: A/V Sync Fix --- ✨
                // Get the amount of data currently in the audio ring buffer.
                SDL_LockMutex(state->pcm_mutex);
                int bytes_in_buffer = state->pcm_ring_write_pos - state->pcm_ring_read_pos;
                SDL_UnlockMutex(state->pcm_mutex);
                
                // Calculate how much time (in seconds) that buffered data represents.
                double buffer_delay = 0.0;
                if (bytes_per_second > 0) {
                    buffer_delay = (double)bytes_in_buffer / bytes_per_second;
                }

                // Calculate the "real" audio clock by subtracting the buffer delay
                // from the last decoded audio frame's timestamp.
                double real_audio_clock = state->audio_clock - buffer_delay;

                // Now, calculate the delay relative to this corrected clock.
                double delta = pts_seconds - real_audio_clock;

                printf("[DECODE] pts_seconds: %.3f, audio_clock_raw: %.3f, buffer_delay: %.3f, real_audio_clock: %.3f, delta: %.3f\n",
                       pts_seconds, state->audio_clock, buffer_delay, real_audio_clock, delta);

                const double MAX_WAIT = 0.1;   // Don't wait more than 100ms
                const double DROP_THRESHOLD = -0.1; // Drop if frame is > 100ms late

                if (delta > 0.01 && delta < MAX_WAIT) {
                    // Frame is early, sleep for the difference.
                    SDL_Delay((unsigned int)(delta * 1000));
                } else if (delta <= DROP_THRESHOLD) {
                    // Frame is too late, drop it.
                    printf("[VIDEO] Dropping late frame (pts=%.3f, real_audio=%.3f, delta=%.3f)\n",
                            pts_seconds, real_audio_clock, delta);
                    av_frame_unref(frame);
                    continue; // Skip to the next packet
                }
                // ✨ --- END: A/V Sync Fix --- ✨

                // =====================================================================

                int w = frame->width;
                int h = frame->height;

                // Create / reuse sws_ctx for this source format & size
                if (!state->sws_ctx) {
                    state->sws_ctx = sws_getContext(w, h, (enum AVPixelFormat)frame->format,
                                                    w, h, AV_PIX_FMT_YUV420P,
                                                    SWS_BILINEAR, NULL, NULL, NULL);
                    if (!state->sws_ctx) {
                        fprintf(stderr, "sws_getContext failed\n");
                    }
                }

                // If we have a valid sws_ctx, convert
                if (state->sws_ctx) {
                    // Convert to AV_PIX_FMT_YUV420P and upload
                    //fprintf(stdout, "[DECODE] converting frame fmt=%d to YUV420P for texture upload...\n", frame->format);

                    sws_scale(state->sws_ctx, (const uint8_t * const*)frame->data, frame->linesize,
                                0, state->video_codec_ctx->height, 
                                state->frame_yuv->data, state->frame_yuv->linesize);

                    // Push FF_REFRESH_EVENT to main thread for rendering
                    //printf("[DECODE] pushing FF_REFRESH_EVENT to main thread for rendering...\n");
                    event.type = FF_REFRESH_EVENT;
                    event.user.data1 = state;
                    SDL_PushEvent(&event);
                        
                }
                else {
                    fprintf(stderr, "[DECODE] no sws_ctx available for conversion (fmt=%d)\n", frame->format);
                }
            }
        }
        av_packet_unref(&pkt);
    }

    av_frame_free(&frame);
    
    // Signal the main loop that we're done
    event.type = FF_QUIT_EVENT;
    SDL_PushEvent(&event);
    
    return 0;
}

/**
 * @brief ✨ Demuxing thread. Reads packets from the stream and enqueues them.
 */
int demux_thread(void *arg) {
    PlayerState *state = (PlayerState *)arg;
    AVPacket pkt;

    while (!state->quit) {
        if (av_read_frame(state->format_ctx, &pkt) < 0) {
            printf("[DEMUX] av_read_frame returned < 0, exiting demux thread.\n");
            break; // EOF or error
        }

        if (pkt.stream_index == state->video_stream_index) {
            //printf("[DEMUX] Read video packet, size=%d pts=%lld\n", pkt.size, (long long)pkt.pts);
            packet_queue_put(&state->video_q, &pkt);
        } else if (pkt.stream_index == state->audio_stream_index) {
            //printf("[DEMUX] Read audio packet, size=%d pts=%lld\n", pkt.size, (long long)pkt.pts);
            packet_queue_put(&state->audio_q, &pkt);
        } else {
            printf("[DEMUX] Discarding packet from stream index %d\n", pkt.stream_index);
            av_packet_unref(&pkt); // Discard packets from other streams
        }
    }
    
    // Signal the end of the stream to the queues
    packet_queue_abort(&state->video_q);
    packet_queue_abort(&state->audio_q);

    return 0;
}

/**
 * @brief Reads raw RTP packets from the DTLS stream and forwards them.
 *
 * This function handles streams from servers that send one RTP packet per
 * DTLS record, without any custom framing headers.
 */
int stream_reader_thread(void* arg) {
    StreamState* stream = (StreamState*)arg;
    stream->quit_flag = 0;
    int thread_exit_status = 0; // 0 for success, -1 for error
    uint8_t buffer[READ_CHUNK_SIZE];
    static uint64_t forwarded = 0, dropped = 0;
    printf("[READER-THREAD] Reader thread started for topic '%s'\n", stream->topic);

    while (!stream->quit_flag) {
        // SSL_read will block until a full DTLS record is received and decrypted.
        int bytes_read = SSL_read(stream->ssl, buffer, sizeof(buffer));

        if (bytes_read > 0) {

            // after SSL_read returned bytes_read into `buffer`
            // Parse RTP seq for logging (if packet is RTP)
            uint16_t rtp_seq = 0;
            if (bytes_read >= 4 && (buffer[0] & 0xC0) == 0x80) {
                rtp_seq = (buffer[2] << 8) | buffer[3];
            }

            // timestamp
            struct timespec ts_recv, ts_send;
            clock_gettime(CLOCK_MONOTONIC, &ts_recv);
            // SUCCESS: 'bytes_read' is the length of the complete RTP packet.
            //debug_rtp(buffer, bytes_read, "CLIENT-FORWARD");
            //track_seq_and_time(buffer, bytes_read, "CLIENT-FORWARD");
            debug_rtp_payload_info(stream, buffer, bytes_read, "READER-THREAD");
            //printf("-------------------------------------\n");
            // Forward the complete RTP packet to FFmpeg's listening port

            ssize_t sent = sendto(stream->forward_sock_fd, buffer, bytes_read, 0,
                   (struct sockaddr*)&stream->forward_addr, sizeof(stream->forward_addr));

            if (sent != bytes_read) {
                if (sent == -1) {
                    int err = errno;
                    // Log and continue - do not crash; helpful for diagnosis
                    fprintf(stderr, "[READER-THREAD] sendto failed (seq=%u) err=%d (%s). bytes_read=%d sent=%zd\n",
                            rtp_seq, err, strerror(err), bytes_read, sent);
                } else {
                    // Partial send (unlikely for UDP) - log it
                    fprintf(stderr, "[READER-THREAD] sendto partial (seq=%u) bytes_read=%d sent=%zd\n",
                            rtp_seq, bytes_read, sent);
                }
            }
            else {
                //Good send -- optional debug log at lower verbosity
                printf("[READER-THREAD] forwarded seq=%u recv_t=%ld.%09ld send_t=%ld.%09ld\n",
                       rtp_seq, ts_recv.tv_sec, ts_recv.tv_nsec, ts_send.tv_sec, ts_send.tv_nsec);
            }

            if (sent == bytes_read) stream->forwarded_packets++;
            else stream->dropped_packets++;
            if ((stream->forwarded_packets + stream->dropped_packets) % 1000 == 0) {
                fprintf(stderr, "[READER-THREAD] forwarded=%" PRIu64 " dropped=%" PRIu64 "\n", stream->forwarded_packets, stream->dropped_packets);
            }

        } else {
            // An error occurred or the connection was closed.
            int err = SSL_get_error(stream->ssl, bytes_read);
            if (err == SSL_ERROR_ZERO_RETURN || err == SSL_ERROR_SSL) {
                printf("[READER-THREAD] DTLS connection closed cleanly for topic '%s'.\n",stream->topic);
                thread_exit_status = -1; // Mark exit as an error
                break;
            } 
            else if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                // This can happen, especially on non-blocking sockets. It's not a fatal error.
                // We can just try again.
                if (stream->retry_connection_count <= 0){
                    fprintf(stderr, "[READER-THREAD][%s] SSL_read timeout after multiple retries. Closing thread.\n", stream->topic, err);
                    thread_exit_status = -1; // Mark exit as an error
                    break;
                }

                fprintf(stderr, "[READER-THREAD][%s] SSL_read timeout (want %d). Retries left: %d\n", stream->topic, err, stream->retry_connection_count);
                stream->retry_connection_count--;
                SDL_Delay(20); // Wait 20ms before retrying to avoid busy-wait
                continue;
            } else {
                fprintf(stderr, "[READER-THREAD] SSL_read error: %d\\n", err);
                ERR_print_errors_fp(stderr);
                thread_exit_status = -1; // Mark exit as an error
                // If we are here, it's a real error or closed connection. Break the loop.
                break;
            }
        }
        printf("\n=====================================\n\n");
    }

    // If the thread is exiting for any reason (cleanly or with an error),
    // signal the main loop to shut down the entire player.
    if (!stream->quit_flag)
    {
        // Avoid pushing multiple quit events
        SDL_Event event;
        event.type = FF_QUIT_EVENT;
        SDL_PushEvent(&event);
    }

    printf("[READER-THREAD] DTLS reader thread for topic '%s' exiting.\\n", stream->topic);
    return thread_exit_status;
}
