/**
 * @file net.c
 * @author LahyUS
 * @date 2025-10-09
 * @brief Implementation of network and SSL/TLS connection functions.
 * This file provides functions to establish UDP and SSL/TLS connections,
 * initialize SSL contexts, and clean up resources.
 * 
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#include "net.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "player.h"
#include <netdb.h> // For getaddrinfo

/**
 * @brief Establishes a standard TCP connection to a server.
 */
int net_connect_tcp(const char* hostname, int port) {
    int sock_fd;
    struct sockaddr_in server_addr;
    struct hostent* server;

    // --- Create Socket ---
    // AF_INET: IPv4, SOCK_STREAM: TCP
    sock_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd < 0) {
        perror("ERROR opening socket");
        return -1;
    }

    // --- Resolve Hostname ---
    server = gethostbyname(hostname);
    if (server == NULL) {
        fprintf(stderr, "ERROR, no such host: %s\n", hostname);
        close(sock_fd);
        return -1;
    }

    // --- Prepare Server Address Structure ---
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    // Copy the server's IP address to the address structure
    memcpy(&server_addr.sin_addr.s_addr, server->h_addr_list[0], server->h_length);
    // Convert port number from host byte order to network byte order
    server_addr.sin_port = htons(port);

    // --- Connect to Server ---
    if (connect(sock_fd, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("ERROR connecting");
        close(sock_fd);
        return -1;
    }

    printf("TCP connection established successfully.\n");
    return sock_fd;
}

/**
 * @brief ✨ REFACTORED: Creates a generic UDP socket.
 */
int net_create_udp_socket(int* fd_out, struct sockaddr_in* addr_out, const char* hostname, int port) {
    struct addrinfo hints = {0};
    struct addrinfo* result;
    char port_str[16];
    int sock_fd = -1;
    int ret;

    // Prepare hints for getaddrinfo to resolve the address
    hints.ai_family = AF_INET;      // We only want IPv4
    hints.ai_socktype = SOCK_DGRAM; // We want a UDP socket
    snprintf(port_str, sizeof(port_str), "%d", port);

    // Resolve the hostname or IP address string
    ret = getaddrinfo(hostname, port_str, &hints, &result);
    if (ret != 0) {
        fprintf(stderr, "getaddrinfo failed for '%s': %s\n", hostname, gai_strerror(ret));
        return -1;
    }

    // Create the socket using the resolved address family
    sock_fd = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (sock_fd < 0) {
        perror("net_create_udp_socket: socket() failed");
        freeaddrinfo(result);
        return -1;
    }

    // Copy the resolved address into our output struct
    memcpy(addr_out, result->ai_addr, result->ai_addrlen);
    *fd_out = sock_fd;

    freeaddrinfo(result); // Clean up the address list
    return 0; // Success
}

/**
 * @brief ✨ Configures options for an internet-facing socket.
 */
int net_configure_socket(int sock_fd, const char* type_of_socket) {
    char* type_of_buffer;
    if (strcmp(type_of_socket, "incoming") == 0) {
        type_of_buffer = "receive";
    }
    else if (strcmp(type_of_socket, "forwarding") == 0) {
        type_of_buffer = "send";
    }
    else {
        fprintf(stderr, "net_configure_socket: Unknown socket type '%s'\n", type_of_socket);
        return -1;
    }

    // Defined char* type_of_buffer above is just a pointer to string literals. But it could hold an array of chars without allocating memory dynamically?
    // Because string literals in C are stored in a read-only section of memory, and the pointer simply points to that location. However, modifying the contents of a string literal is undefined behavior. In this case, we are only using the pointer to reference the string for printing purposes, so it is safe.
    // But if we needed to modify the string, we would need to allocate memory dynamically or use a character array.

    // 1. Set and Verify the Receive Buffer Size
    int requested_buf_size = MAX_RECV_BUF_SIZE;
    printf("Attempting to set UDP %s buffer to %d bytes...\n", type_of_buffer, requested_buf_size);
    if (setsockopt(sock_fd, SOL_SOCKET, SO_RCVBUF, &requested_buf_size, sizeof(requested_buf_size)) == -1) {
        perror("setsockopt SO_RCVBUF failed");
    }

    // Verification step
    int actual_buf_size = 0;
    socklen_t optlen = sizeof(actual_buf_size);
    if (getsockopt(sock_fd, SOL_SOCKET, SO_RCVBUF, &actual_buf_size, &optlen) == -1) {
        perror("getsockopt SO_RCVBUF failed");
    } else {
        printf("Kernel actually set UDP %s buffer to %d bytes.\n", type_of_buffer, actual_buf_size);
        if (actual_buf_size < 1024 * 1024) {
            printf("WARNING: %s buffer is small. Packet loss is likely.\n", type_of_buffer);
        }
    }

    // 2. Set Receive Timeout
    struct timeval tv = {.tv_sec = 5, .tv_usec = 0}; // 5-second timeout
    if (setsockopt(sock_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        perror("setsockopt SO_RCVTIMEO failed");
        return -1; // This is a critical failure
    }
    printf("Set 5-second %s timeout on %s socket.\n", type_of_buffer, type_of_socket);

    return 0; // Success
}

/**
 * @brief Initializes the DTLS library and loads client credentials.
 * @param cert_file Path to the client's certificate file (.crt).
 * @param key_file Path to the client's private key file (.key).
 * @param ca_file Path to the CA certificate file for server verification.
 * @return A pointer to the SSL_CTX on success, NULL on failure.    
 */
SSL_CTX* net_init_ssl_ctx(const char* cert_file, const char* key_file, const char* ca_file) {
    SSL_library_init();
    OpenSSL_add_all_algorithms();
    SSL_load_error_strings();

    const SSL_METHOD* method = DTLS_client_method();
    SSL_CTX* ctx = SSL_CTX_new(method);
    if (ctx == NULL) {
        ERR_print_errors_fp(stderr);
        return NULL;
    }

    // --- NEW: Load the client certificate ---
    if (SSL_CTX_use_certificate_file(ctx, cert_file, SSL_FILETYPE_PEM) <= 0) {
        fprintf(stderr, "ERROR: Failed to load client certificate file.\n");
        ERR_print_errors_fp(stderr);
        SSL_CTX_free(ctx);
        return NULL;
    }
    printf("Client certificate loaded successfully.\n");

    // --- NEW: Load the client private key ---
    if (SSL_CTX_use_PrivateKey_file(ctx, key_file, SSL_FILETYPE_PEM) <= 0) {
        fprintf(stderr, "ERROR: Failed to load client private key file.\n");
        ERR_print_errors_fp(stderr);
        SSL_CTX_free(ctx);
        return NULL;
    }
    printf("Client private key loaded successfully.\n");

    // ✨ --- ADDED: CONFIGURE SERVER VERIFICATION ---
    // Load the CA cert that we will use to verify the server
    if (strcmp(ca_file, "none") != 0){ 
        if (SSL_CTX_load_verify_locations(ctx, ca_file, NULL) == 0) {
            fprintf(stderr, "ERROR: Failed to load CA certificate file.\n");
            ERR_print_errors_fp(stderr);
            SSL_CTX_free(ctx);
            return NULL;
        }
        printf("CA certificate loaded successfully.\n");
        
        // Set the verification mode
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    }
    
    // ---------------------------------------------

    // --- NEW: Check if the private key matches the certificate ---
    if (!SSL_CTX_check_private_key(ctx)) {
        fprintf(stderr, "ERROR: Private key does not match the public certificate.\n");
        SSL_CTX_free(ctx);
        return NULL;
    }
    printf("Client key and certificate verified.\n");
    return ctx;
}

/**
 * @brief Establishes an SSL/TLS connection over an existing UDP socket.
 */
SSL* net_connect_ssl(SSL_CTX* ctx, int sock_fd) {
    // --- Create SSL Connection Object ---
    SSL* ssl = SSL_new(ctx);
    if (ssl == NULL) {
        fprintf(stderr, "Could not create SSL object.\n");
        ERR_print_errors_fp(stderr);
        return NULL;
    }

    // --- Attach Socket to SSL Object ---
    // This links the SSL engine to our established TCP connection.
    if (SSL_set_fd(ssl, sock_fd) == 0) {
        fprintf(stderr, "Could not attach socket to SSL object.\n");
        ERR_print_errors_fp(stderr);
        SSL_free(ssl);
        return NULL;
    }

    // --- Perform SSL/TLS Handshake ---
    // This is where the client and server negotiate cryptographic parameters.
    if (SSL_connect(ssl) <= 0) {
        fprintf(stderr, "SSL handshake failed.\n");
        ERR_print_errors_fp(stderr);
        SSL_free(ssl);
        return NULL;
    }

    printf("DTLS handshake successful. Encrypted channel is ready.\n");
    printf("Using cipher: %s\n", SSL_get_cipher(ssl));
    return ssl;
}

/**
 * @brief Cleans up network and SSL resources.
 */
void net_cleanup(int sock_fd, SSL* ssl, SSL_CTX* ctx) {
    // Gracefully shut down the SSL connection
    if (ssl) {
        SSL_shutdown(ssl);
        SSL_free(ssl);
    }
    // Close the underlying TCP socket
    if (sock_fd >= 0) {
        close(sock_fd);
    }
    // Free the SSL context
    if (ctx) {
        SSL_CTX_free(ctx);
    }
    // Clean up OpenSSL error strings and algorithms
    ERR_free_strings();
    EVP_cleanup();
}