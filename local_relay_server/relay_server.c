// File: relay_server.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <openssl/ssl.h>
#include <openssl/err.h>

#define RTP_SOURCE_PORT 1234
#define DTLS_LISTEN_PORT 8080
#define BUFFER_SIZE 4096
// In relay_server.c

int main() {
    SSL_CTX *ctx;
    SSL *ssl;
    int source_fd, client_fd;
    struct sockaddr_in source_addr, client_listen_addr, client_conn_addr;
    uint8_t buffer[BUFFER_SIZE];
    socklen_t client_len = sizeof(client_conn_addr);
    
    // --- Initialize OpenSSL ---
    SSL_library_init();
    OpenSSL_add_all_algorithms();
    SSL_load_error_strings();

    ctx = SSL_CTX_new(DTLS_server_method());
    if (!ctx) {
        ERR_print_errors_fp(stderr);
        return 1;
    }
    if (SSL_CTX_use_certificate_file(ctx, "./cert/server.crt", SSL_FILETYPE_PEM) <= 0 ||
        SSL_CTX_use_PrivateKey_file(ctx, "./cert/server.key", SSL_FILETYPE_PEM) <= 0 ||
        !SSL_CTX_check_private_key(ctx)) {
        fprintf(stderr, "Error setting up cert/key.\n");
        return 1;
    }
    printf("Server certificate and key loaded.\n");

    // --- Create Socket for incoming RTP stream (from FFmpeg) ---
    source_fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&source_addr, 0, sizeof(source_addr));
    source_addr.sin_family = AF_INET;
    source_addr.sin_addr.s_addr = INADDR_ANY;
    source_addr.sin_port = htons(RTP_SOURCE_PORT);
    if (bind(source_fd, (struct sockaddr *)&source_addr, sizeof(source_addr)) < 0) {
        perror("RTP source bind failed");
        return 1;
    }
    printf("Listening for RTP source on UDP port %d\n", RTP_SOURCE_PORT);

    // --- Create Socket for DTLS client connections ---
    client_fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&client_listen_addr, 0, sizeof(client_listen_addr));
    client_listen_addr.sin_family = AF_INET;
    client_listen_addr.sin_addr.s_addr = INADDR_ANY;
    client_listen_addr.sin_port = htons(DTLS_LISTEN_PORT);
    if (bind(client_fd, (struct sockaddr *)&client_listen_addr, sizeof(client_listen_addr)) < 0) {
        perror("DTLS client bind failed");
        return 1;
    }
    printf("Waiting for player connection on DTLS port %d\n", DTLS_LISTEN_PORT);

    // --- Wait for a client connection and perform the handshake ---
    // This must block until a client sends its initial packet
    BIO_dgram_get_peer(BIO_new_dgram(client_fd, BIO_NOCLOSE), (BIO_ADDR*)&client_conn_addr);

    ssl = SSL_new(ctx);
    BIO *bio = BIO_new_dgram(client_fd, BIO_NOCLOSE);
    SSL_set_bio(ssl, bio, bio);

    // Set a timeout on the socket so the handshake doesn't block forever
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    
    // Non-blocking handshake loop
    int ret = 0;
    while(ret <= 0) {
        ret = DTLSv1_listen(ssl, (BIO_ADDR *)&client_conn_addr);
        if (ret < 0) {
            perror("DTLSv1_listen failed");
            break;
        }
    }

    printf("Player handshake initiated... waiting for SSL_accept.\n");

    // After DTLSv1_listen, we MUST complete the handshake with SSL_accept
    while(ret <= 0) {
        ret = SSL_accept(ssl);
        if (ret <= 0) {
            int err = SSL_get_error(ssl, ret);
            if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
                fprintf(stderr, "SSL_accept failed.\n");
                ERR_print_errors_fp(stderr);
                return 1; // Handshake failed permanently
            }
            // If it's WANT_READ/WANT_WRITE, we just loop again
        }
    }
    
    printf("Connection established. Entering relay loop...\n");
    // --- Main Relay Loop ---
    while (1) {
        ssize_t rtp_len = recvfrom(source_fd, buffer, BUFFER_SIZE, 0, NULL, NULL);
        if (rtp_len > 0) {
            if (SSL_write(ssl, buffer, rtp_len) <= 0) {
                fprintf(stderr, "SSL_write failed.\n");
                ERR_print_errors_fp(stderr);
            }
        }
    }

    // --- Cleanup ---
    close(source_fd);
    close(client_fd);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    return 0;
}