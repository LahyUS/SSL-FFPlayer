// File: udp_listener.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define BUFFER_SIZE 2048

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        return 1;
    }

    int port = atoi(argv[1]);
    int sock_fd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);
    uint8_t buffer[BUFFER_SIZE];

    // Create UDP socket
    sock_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock_fd < 0) {
        perror("socket creation failed");
        return 1;
    }

    // Prepare the server address structure
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY; // Listen on all interfaces
    server_addr.sin_port = htons(port);

    // Bind the socket to the port
    if (bind(sock_fd, (const struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind failed");
        close(sock_fd);
        return 1;
    }

    printf("UDP listener started on port %d. Waiting for packets...\n", port);

    uint16_t last_seq = 0;
    int first_packet = 1;

    while (1) {
        ssize_t len = recvfrom(sock_fd, buffer, BUFFER_SIZE, 0, (struct sockaddr *)&client_addr, &client_len);

        if (len >= 4) { // Basic check for RTP header size
            uint16_t seq = (buffer[2] << 8) | buffer[3];
            printf("[LISTENER] Received packet seq=%u, size=%zd\n", seq, len);

            if (!first_packet) {
                uint16_t expected = last_seq + 1;
                if (seq != expected) {
                    printf("[LISTENER - LOSS DETECTED] Gap! Expected=%u, Got=%u\n", expected, seq);
                }
            }
            last_seq = seq;
            first_packet = 0;
        }
    }

    close(sock_fd);
    return 0;
}