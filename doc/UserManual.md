# SSL-FFPlayer User Manual

## 1\. Introduction 📜

Welcome to **SSL-FFPlayer**, a high-performance, secure media player designed for real-time streaming of audio and video.

The application is built in C and uses a multi-threaded architecture to ensure smooth playback, even under demanding network conditions. It leverages a powerful stack of industry-standard libraries:

  * **OpenSSL**: For establishing a secure **DTLS (Datagram Transport Layer Security)** connection to encrypt media streams.
  * **FFmpeg**: As the core media framework for robust demuxing and decoding of audio and video packets.
  * **SDL2**: For creating the display window, handling user input, rendering video frames, and managing low-latency audio playback.

This manual will guide you through the process of compiling, running, and configuring the player.

-----

## 2\. Features ✨

  * **Secure Streaming**: All media is transported over an encrypted DTLS channel.
  * **Real-Time Playback**: Optimized for low-latency RTP (Real-time Transport Protocol) streams.
  * **Supported Codecs**:
      * Video: **H.264** 
      * Audio: **PCM mu-law (G.711 mu-law)** 
  * **Multi-Threaded Architecture**: Decouples networking, demuxing, decoding, and rendering for maximum performance and stability.
  * **Robust Audio Playback**: A "push-pull" audio model with a ring buffer minimizes the risk of audio stuttering or glitches.
  * **A/V Synchronization**: A master audio clock is used to synchronize video playback, dropping or delaying frames as needed to prevent drift.

-----

## 3\. System Requirements 🖥️

To compile and run the player, your system must have the following components installed:

  * **Operating System**: A Linux-based distribution (e.g., Ubuntu, Debian, Fedora).
  * **Build Tools**:
      * `gcc` compiler
      * `make`
      * `pkg-config`
  * **Development Libraries**:
      * **FFmpeg**: `libavformat`, `libavcodec`, `libswscale`, `libswresample`, `libavutil`
      * **SDL2**: `sdl2`
      * **OpenSSL**: `libssl`, `libcrypto`

**Example Dependency Installation (Ubuntu/Debian):**

```bash
sudo apt-get update
sudo apt-get install build-essential pkg-config libavformat-dev libavcodec-dev libswscale-dev libswresample-dev libavutil-dev libsdl2-dev libssl-dev
```

-----

## 4\. Compilation 🛠️

The project uses a `Makefile` that simplifies the compilation process.

1.  **Obtain the Source Code**
    Clone the project repository to your local machine (or ensure all provided source files are in one directory).

    ```bash
    git clone <your-repository-url>
    cd <project-directory>
    ```

2.  **Compile the Application**
    Run the `make` command from the root directory of the project.

    ```bash
    make
    ```

    This command will:

      * Create a `build` directory if it doesn't already exist.
      * Compile all `.c` source files into object files (`.o`) and place them inside the `build` directory.
      * Link the object files to create the final executable, `ssl_ffplayer`, also located in the `build` directory.

3.  **Cleaning the Build**
    To remove the `build` directory and all compiled files, run the `make clean` command.

    ```bash
    make clean
    ```

-----

## 5\. Usage ▶️

The player is a command-line application that requires seven arguments to run.

### **Command Syntax**
Firstly, you need to obtain the cert and key from the server and store them in 'cert/' directory.

From within the project's root directory, run the executable with the following arguments:

```bash
./build/ssl_ffplayer <server_ip> <port> <cert> <key> <ca_cert> <sdp_file>
```

### **Argument Descriptions**

| Argument      | Description                                                                                                                                                              |
| :------------ | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `<server_ip>` | The IP address or hostname of the DTLS media server.                                                                                                                     |
| `<port>`      | The port number the server is listening on.                                                                                                                              |
| `<cert>`      | The file path to the client's public SSL certificate file (e.g., `client.crt`).                                                                                          |
| `<key>`       | The file path to the client's private SSL key file (e.g., `client.key`).                                                                                                 |
| `<ca_cert>`   | The file path to the Certificate Authority (CA) certificate for verifying the server. Use the string `none` to disable server verification.                 |
| `<sdp_file>`  | The file path to the **Session Description Protocol (.sdp)** file. This file tells FFmpeg what codecs to expect and which local ports to listen on for the RTP streams.    |

### **Example Command**

This example is based on a successful run from the provided logs.

```bash
./build/ssl_ffplayer 27.71.234.88 8080 ./cert/client_signed.crt ./cert/client.key none ./sdp/relay.sdp
```

-----

## 6\. Configuration ⚙️

### **The SDP File**

The SDP file is the primary configuration file for the media streams. It instructs FFmpeg on how to interpret the locally forwarded RTP packets. The player is hardcoded to forward video to port `5006` and audio to port `5008` on `127.0.0.1`.

Your SDP file should look similar to this:

```sdp
v=0
o=- 0 0 IN IP4 127.0.0.1
s=RTP Push
c=IN IP4 127.0.0.1
t=0 0
m=audio 5008 RTP/AVP 0
a=rtpmap:0 PCMU/8000
m=video 5006 RTP/AVP 96
a=rtpmap:96 H264/90000
a=fmtp:96 packetization-mode=1
```

### **Source Code Constants**

Certain parameters are hardcoded as constants in the source header files. Modifying these requires recompiling the application.

  * **`net.h`**: Defines local forwarding ports (`FFMPEG_VIDEO_LISTEN_PORT`, `FFMPEG_AUDIO_LISTEN_PORT`) and stream topic names.
  * **`player.h`**: Defines FFmpeg options and buffer sizes like `AUDIO_BUFFER_SIZE`.

-----

## 7\. Troubleshooting 🧐

| Issue                                                              | Cause & Solution                                                                                                                                                                                                                                                             |
| :----------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`Usage: ./ssl_ffplayer <server_ip> ...`** | You provided an incorrect number of command-line arguments. **Solution**: Ensure all seven arguments are present and in the correct order.                                                                                                                        |
| **Player starts but hangs at `waiting for stream...`** | FFmpeg is not receiving any packets on the local UDP ports. **Possible Causes**: 1. The server is not running or streaming. 2. The DTLS handshake failed; check that your certificate and key paths are correct. 3. A local or network firewall is blocking the connection.    |
| **`sendto failed (Bad file descriptor)` error and crash** | This is a known race condition that can occur during shutdown, where a network thread attempts to use a socket that the main thread has already closed. **Workaround**: This issue is under investigation. The crash only occurs on exit and does not affect playback. |
| **Video is blocky, distorted, or freezes** | The logs may show messages like `RTP: missed X packets` or `concealing ... errors`. This is a direct result of **network packet loss**. **Solution**: Ensure you have a stable network connection to the server.                                                         |
| **No Audio or Video** | Check that the codecs and ports in your `.sdp` file match what the server is sending and what is configured in `net.h`. The player expects `H264` video and `PCMU` (G.711) audio.                                                                                     |

### **Generating Logs**

For debugging, it is highly recommended to redirect the console output to a log file. This captures all of FFmpeg's verbose output and the player's internal debug messages.

```bash
./build/ssl_ffplayer <args...> > player_log.txt 2>&1
```