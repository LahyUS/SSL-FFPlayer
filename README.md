# SSL-FFPlayer: A Secure Real-Time Media Player

[](https://www.google.com/search?q=https://github.com/lahyus/ssl-ffplayer)

**SSL-FFPlayer** is a high-performance, multi-threaded C application for streaming secure, real-time audio and video. It uses DTLS via **OpenSSL** to receive encrypted RTP streams, **FFmpeg** for demuxing and decoding, and **SDL2** for rendering video and playing audio.

The architecture is designed to be robust and resilient, separating networking, decoding, and rendering into distinct threads to ensure a smooth, low-latency playback experience.

-----

## ✨ Features

  * **Secure Streaming**: All media is transported over an encrypted DTLS channel using OpenSSL.
  * **Real-Time Playback**: Optimized for low-latency RTP (Real-time Transport Protocol) streams.
  * **Multi-Threaded Architecture**: A decoupled pipeline isolates networking, demuxing, decoding, and rendering for maximum performance.
  * **Robust "Push-Pull" Audio**: A dedicated audio decode thread pushes PCM data to a ring buffer, while a lightweight SDL callback pulls data for playback. This model virtually eliminates audio stuttering.
  * **A/V Synchronization**: Uses an audio master clock to synchronize video playback, intelligently dropping or delaying frames to prevent drift.
  * **Supported Codecs**:
      * Video: **H.264**
      * Audio: **PCM mu-law (G.711)**

-----

## 🖥️ System Requirements

To compile and run the player, your system must have the following components installed:

  * **OS**: A Linux-based distribution (e.g., Ubuntu, Debian, Fedora).
  * **Build Tools**: `gcc`, `make`, `pkg-config`.
  * **Development Libraries**: FFmpeg, SDL2, and OpenSSL.

**Example Dependency Installation (Ubuntu/Debian):**

```bash
sudo apt-get update
sudo apt-get install build-essential pkg-config libavformat-dev libavcodec-dev libswscale-dev libswresample-dev libavutil-dev libsdl2-dev libssl-dev
```

-----

## 🛠️ Compilation

The project includes a `Makefile` that handles the entire build process.

1.  **Clone the repository:**

    ```bash
    git clone <your-repository-url>
    cd ssl-ffplayer
    ```

2.  **Compile the application:**

    ```bash
    make
    ```

    This command compiles all source files into a `build/` directory and creates the final executable at `build/ssl_ffplayer`.

3.  **Clean the build:**
    To remove all compiled files and the `build/` directory, run:

    ```bash
    make clean
    ```

-----

## ▶️ Usage

The player is a command-line application that requires seven arguments to run.

### **Command Syntax**

```bash
./build/ssl_ffplayer <server_ip> <port> <cert> <key> <ca_cert> <sdp_file>
```

### **Argument Descriptions**

| Argument      | Description                                                                                                                                                              |
| :------------ | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `<server_ip>` | The IP address or hostname of the DTLS media server.                                                                                                                     |
| `<port>`      | The port number the server is listening on.                                                                                                                              |
| `<cert>`      | The file path to the client's public SSL certificate file (`.crt`).                                                                                                      |
| `<key>`       | The file path to the client's private SSL key file (`.key`).                                                                                                             |
| `<ca_cert>`   | The file path to the Certificate Authority (CA) certificate. Use the string `none` to disable server verification.                                        |
| `<sdp_file>`  | The file path to the **Session Description Protocol (.sdp)** file that tells FFmpeg which local ports to listen on.                                                          |

### **Example Command**

```bash
./build/ssl_ffplayer 27.71.234.88 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp
```

-----

## 📊 System Architecture

The player's architecture is a top-down data pipeline that passes media from the network to the screen and speakers through a series of specialized, concurrent threads.

-----

## 📂 Project Structure

| File(s)                     | Description                                                                                             |
| :-------------------------- | :------------------------------------------------------------------------------------------------------ |
| **`main.c`** | Main entry point, argument parsing, and top-level orchestration.                                        |
| **`player.c` / `.h`** | Core player logic, including initialization/cleanup of all subsystems and the main SDL event loop.        |
| **`media_thread.c` / `.h`** | Contains the implementation for all concurrent tasks: network reading, demuxing, and A/V decoding.      |
| **`net.c` / `.h`** | Handles low-level networking, including UDP socket management and the OpenSSL/DTLS handshake.           |
| **`AV_queue.c` / `.h`** | Implements a thread-safe, blocking FIFO queue for passing `AVPacket`s between threads.                  |
| **`utility.c` / `.h`** | Helper functions for debugging, primarily for logging and inspecting RTP packet headers.                |
| **`Makefile`** | The build script for compiling the project.                                                             |

-----

## 🧐 Troubleshooting

  * **Hangs at "waiting for stream..."**: FFmpeg is not receiving packets. Check that the server is streaming, your certificates are valid, and no firewalls are blocking the connection.
  * **`sendto failed (Bad file descriptor)` on Exit**: This is a known shutdown race condition. It does not affect playback and occurs when the main thread closes a socket before the network thread is fully terminated.
  * **Video Corruption/Freezing**: The logs will likely show `RTP: missed X packets`. This is caused by network packet loss. A stable network connection is required for smooth playback.