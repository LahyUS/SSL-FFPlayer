/**
 * @file main.c
 * @author LahyUS
 * @date 2025-10-09
 * @brief Main entry point for the SSL-FFPlayer application.
 * This file initializes the player state, sets up network and SSL connections,
 * and starts the main event loop for video and audio playback using FFmpeg and SDL2.
 * 
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#include <stdio.h>
#include "player.h"

int main(int argc, char* argv[]) {
    if (argc != 7) {
        fprintf(stderr, "Usage: %s <server_ip> <port> <cert> <key> <ca_cert> <sdp_file>\n", argv[0]);
        return 1;
    }

    const char* hostname = argv[1];
    int port = atoi(argv[2]);
    const char* cert_file = argv[3];
    const char* key_file = argv[4];
    const char* ca_file = argv[5];
    const char* sdp_file = argv[6];

    printf("SSL-FFPlayer starting...\n");
    
    PlayerState state = {0};

    int init_result = player_init(&state, hostname, port, cert_file, key_file, ca_file, sdp_file);

    if (init_result == 0) {
        // --- Media Mode ---
        printf("Media stream detected. Starting player...\n");
        player_run(&state);
    } else {
        // --- Failure ---
        fprintf(stderr, "Failed to initialize the player connection.\n");
        return 1;
    }

    // Cleanup is called after either mode finishes.
    player_cleanup(&state);

    printf("SSL-FFPlayer Player shut down gracefully.\n");
    return 0;
}
