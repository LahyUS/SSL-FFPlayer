/**
 * @file net.h
 * @author LahyUS
 * @date 2025-10-09
 * @brief Header file for network and SSL/TLS connection functions.
 * This file declares functions for establishing UDP and SSL/TLS connections,
 * initializing SSL contexts, and cleaning up resources.
 * 
 * Copyright (C) 2025 Ampacs International Corp.
 * All Rights Reserved.
 * This program is company proprietary and confidential.
 * Unauthorized copying of this file, via any medium is strictly prohibited.
 * Proprietary and confidential.
 */

#ifndef NET_H
#define NET_H

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <netinet/in.h>

#define MAX_RECV_BUF_SIZE 4 * 1024 * 1024
#define FFMPEG_LISTEN_IP "127.0.0.1"
#define SERVER_STREAM_VIDEO_TOPIC "test_video"
#define FFMPEG_VIDEO_LISTEN_PORT  5006
#define SERVER_STREAM_AUDIO_TOPIC "test_audio"
#define FFMPEG_AUDIO_LISTEN_PORT  5008
/**
 * @brief Establishes a standard TCP connection to a server.
 * @param hostname The IP address or hostname of the server.
 * @param port The port number to connect to.
 * @return The socket file descriptor on success, -1 on failure.
 */
int net_connect_tcp(const char* hostname, int port);

/**
 * @brief ✨ Creates a general-purpose UDP socket and prepares its address structure.
 * This helper function is used for creating the local forwarding socket.
 * It does NOT call connect().
 *
 * @param fd_out Pointer to store the new socket file descriptor.
 * @param addr_out Pointer to the sockaddr_in structure to populate.
 * @param hostname The destination hostname or IP address string (e.g., "127.0.0.1").
 * @param port The destination port.
 * @return 0 on success, -1 on failure.
 */
int net_create_udp_socket(int* fd_out, struct sockaddr_in* addr_out, const char* hostname, int port);

/**
 * @brief ✨ Configures options specifically for a socket.
 *
 * This helper sets and verifies a large buffer and a timeout,
 * which are critical for preventing packet loss and avoiding infinite blocking.
 *
 * @param sock_fd The file descriptor of the socket to configure.
 * @return 0 on success, -1 on failure.
 */
int net_configure_socket(int sock_fd, const char* type_of_socket);

/**
 * @brief Initializes the OpenSSL library and creates a new DTLS context.
 * This now also loads the client certificate and private key for authentication.
 *
 * @param cert_file Path to the client's certificate file (.crt).
 * @param key_file Path to the client's private key file (.key).
 * @return A pointer to the SSL_CTX on success, NULL on failure.
 */
SSL_CTX* net_init_ssl_ctx(const char* cert_file, const char* key_file, const char* ca_file);

/**
 * @brief Establishes an SSL/TLS connection over an existing UDP socket.
 * @param ctx The SSL context created by net_init_ssl_ctx.
 * @param sock_fd The UDP socket file descriptor.
 * @return A pointer to the SSL connection object on success, NULL on failure.
 */
SSL* net_connect_ssl(SSL_CTX* ctx, int sock_fd);

/**
 * @brief Cleans up network and SSL resources.
 * @param sock_fd The UDP socket file descriptor to close.
 * @param ssl The SSL connection object to free.
 * @param ctx The SSL context to free.
 */
void net_cleanup(int sock_fd, SSL* ssl, SSL_CTX* ctx);

#endif // NET_H