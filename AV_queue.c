/**
 * @file AV_queue.c
 * @author LahyUS
 * @date 2025-10-09
 * @brief Implementation file for the packet queue used for audio buffering in the player.
 *
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#include "AV_queue.h"

/**
 * @brief Initializes the packet queue.
 * @param q The packet queue to be initialized.
 */
void packet_queue_init(PacketQueue *q) {
    printf("[DEBUG] packet_queue_init called.\n");
    memset(q, 0, sizeof(PacketQueue));
    printf("[DEBUG] packet_queue_init set the packet queue.\n");
    q->mutex = SDL_CreateMutex();
    q->cond = SDL_CreateCond();
    printf("[DEBUG] packet_queue_init exits.\n");
}

/**
 * @brief Adds a packet to the packet queue.
 * @param q The packet queue.
 * @param pkt The packet to be added.
 * @return 0 on success, -1 on failure.
 */
int packet_queue_put(PacketQueue *q, AVPacket *pkt) {
    //printf("[DEBUG] packet_queue_put called.\n");
    AVPacketNode *temp_pkt;

    // Do not accept new packets if the queue is being aborted.
    if (q->quit) {
        printf("[DEBUG] packet_queue_put aborted due to quit flag.\n");
        return -1;
    }

    temp_pkt = av_malloc(sizeof(AVPacketNode));
    if (!temp_pkt) {
        printf("[DEBUG] packet_queue_put av_malloc failed.\n");
        return -1;
    }
    memset(temp_pkt, 0, sizeof(AVPacketNode));

    // Initialize and take a reference to the packet data so the queue owns it.
    av_init_packet(&temp_pkt->pkt);
    if (av_packet_ref(&temp_pkt->pkt, pkt) < 0) {
        printf("[DEBUG] packet_queue_put av_packet_ref failed.\n");
        av_free(temp_pkt);
        return -1;
    }
    temp_pkt->next = NULL;

    SDL_LockMutex(q->mutex);

    // If queue is empty, add as first packet
    if (q->last_pkt == NULL) {
        q->first_pkt = temp_pkt;
    } 
    // Else, append to the end of the queue
    else {
        q->last_pkt->next = temp_pkt;
    }

    q->last_pkt = temp_pkt; // Update last packet pointer
    q->nb_packets++; // Increment packet count
    q->size += temp_pkt->pkt.size; // Update total size

    SDL_CondSignal(q->cond);

    SDL_UnlockMutex(q->mutex);

    //printf("[DEBUG] packet_queue_put exits.\n");
    return 0;
}

/**
 * @brief Retrieves a packet from the packet queue.
 * @param q The packet queue.
 * @param pkt The packet to be filled.
 * @param block If non-zero, block until a packet is available.
 * @return 1 if a packet was retrieved, 0 if no packet was available and non-blocking, -1 on error.
 */
int packet_queue_get(PacketQueue *q, AVPacket *pkt, int block) {
    //printf("[DEBUG] packet_queue_get called.\n");
    AVPacketNode *temp_pkt;
    int ret;

    SDL_LockMutex(q->mutex);

    for (;;) {
        if (q->quit) {
            ret = -1;
            printf("[DEBUG] packet_queue_get aborted due to quit flag.\n");
            break;
        }

        // Get the first packet in the queue
        temp_pkt = q->first_pkt;
        if (temp_pkt) {
            q->first_pkt = temp_pkt->next;
            if (!q->first_pkt) {
                // if queue is empty after removal, clear last pointer
                q->last_pkt = NULL;
            }
            // Update queue size and count
            q->nb_packets--;
            q->size -= temp_pkt->pkt.size;

            // Move the packet reference from the node into the caller packet.
            av_packet_move_ref(pkt, &temp_pkt->pkt);
            // temp_pkt->pkt is now empty; safe to free node
            av_packet_unref(&temp_pkt->pkt); // defensive: should be a no-op after move_ref
            av_free(temp_pkt);
            ret = 1;
            break;
        } else if (!block) {
            ret = 0;
            break;
        } else {
            SDL_CondWait(q->cond, q->mutex);
        }
    }

    SDL_UnlockMutex(q->mutex);
    //printf("[DEBUG] packet_queue_get exits.\n");
    return ret;
}

void packet_queue_abort(PacketQueue *q) {
    SDL_LockMutex(q->mutex);
    q->quit = 1;
    SDL_CondSignal(q->cond);
    SDL_UnlockMutex(q->mutex);
}

/**
 * @brief Flushes the packet queue, freeing all packets.
 * @param q The packet queue to be flushed.
 */
void packet_queue_flush(PacketQueue *q) {
    printf("[DEBUG] packet_queue_flush called.\n");
    SDL_LockMutex(q->mutex);
    AVPacketNode *p = q->first_pkt;

    while (p) {
        AVPacketNode *next = p->next;
        // free the stored packet and the node
        av_packet_unref(&p->pkt);
        av_free(p);
        p = next;
    }

    q->first_pkt = q->last_pkt = NULL;
    q->nb_packets = 0;
    q->size = 0;
    
    // wake any waiters
    SDL_CondBroadcast(q->cond);
    SDL_UnlockMutex(q->mutex);

    // Destroy sync primitives (safe to do at cleanup time)
    if (q->cond) { SDL_DestroyCond(q->cond); q->cond = NULL; }
    if (q->mutex) { SDL_DestroyMutex(q->mutex); q->mutex = NULL; }
    printf("[DEBUG] packet_queue_flush exits.\n");
}