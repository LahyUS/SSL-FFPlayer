/**
 * @file AV_queue.h
 * @author LahyUS
 * @date 2025-10-09
 * @brief Header file for the packet queue used for audio buffering in the player.
 *
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */


#ifndef AV_QUEUE_H
#define AV_QUEUE_H

#include <SDL2/SDL.h> // For SDL_Window, SDL_Renderer, SDL_Texture, SDL_Thread
#include <libavformat/avformat.h> // For AVFormatContext
#include <libavcodec/avcodec.h> // For AVCodecContext
#include <libswresample/swresample.h> // ✨ For audio conversion

// ✨ Packet queue for thread-safe media (audio/video) buffering
typedef struct AVPacketNode {
    AVPacket pkt;
    struct AVPacketNode *next;
} AVPacketNode;

typedef struct PacketQueue {
    AVPacketNode *first_pkt, *last_pkt; // Pointers to the first and last packets
    int nb_packets; // Number of packets in the queue
    int size; // Total size of packets in the queue
    int quit; // ✨ New: Flag to signal threads to stop waiting
    SDL_mutex *mutex;
    SDL_cond *cond;
} PacketQueue;
// ---


// ✨ Packet queue implementation
void packet_queue_init(PacketQueue *q);

/**
 * @brief Adds a packet to the packet queue.
 * @param q The packet queue.
 * @param pkt The packet to be added.
 * @return 0 on success, -1 on failure.
 */
int packet_queue_put(PacketQueue *q, AVPacket *pkt);

/**
 * @brief Retrieves a packet from the packet queue.
 * @param q The packet queue.
 * @param pkt The packet to be filled.
 * @param block If non-zero, block until a packet is available.
 * @return 1 if a packet was retrieved, 0 if no packet was available and non-blocking, -1 on error.
 */
int packet_queue_get(PacketQueue *q, AVPacket *pkt, int block);

/**
 * @brief ✨ Aborts the packet queue, waking up any waiting threads.
 * @param q The packet queue.
 */
void packet_queue_abort(PacketQueue *q);

/**
 * @brief ✨ Flushes the packet queue, unreferencing all packets.
 * This should be called before destroying the queue to prevent memory leaks.
 * @param q The packet queue.
 */
void packet_queue_flush(PacketQueue *q);

#endif // AV_QUEUE_H