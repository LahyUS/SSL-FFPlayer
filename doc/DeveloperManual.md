
# Developer Documentation: SSL-FFPlayer

## 1. Overview
### **1.1. Introduction** 👨‍💻

This document provides a technical deep-dive into the architecture and internal workings of the **SSL-FFPlayer**. It is intended for developers who will be maintaining or extending the project.

The player is a multi-threaded C application designed for secure, real-time media streaming. The architecture is built on a decoupled pipeline model to isolate tasks and maximize performance. The core technology stack consists of:

* **OpenSSL**: For DTLS-encrypted RTP stream reception.
* **FFmpeg**: For demuxing and decoding media.
* **SDL2**: For windowing, audio output, and thread management.

### **1.2. Core Architectural Philosophy** 🏛️

The system is designed around a **decoupled, multi-threaded pipeline**. The primary goal is to prevent any single operation (like network I/O, decoding, or rendering) from blocking another. This is crucial for maintaining smooth, low-latency playback.

Data flows through a series of specialized threads, with thread-safe queues and a ring buffer acting as the connective tissue. This design provides resilience against network jitter and variations in decoding complexity.

---

## 2. Threading Model and Data Flow 🌊

The application operates across six distinct thread contexts, each with a specific responsibility.



### **2.1. The Data Pipeline**

1.  **Network Reception (`stream_reader_thread` x2)**: Two high-priority threads each create a DTLS connection. One subscribes to the `test_video` topic, the other to `test_audio`. Each thread blocks on `SSL_read()`, and upon receiving a decrypted RTP packet, it immediately forwards it to a local UDP port (5006 for video, 5008 for audio).

2.  **Demuxing (`demux_thread`)**: A single demuxer thread uses FFmpeg to read from an SDP file that points to the local UDP ports. It runs a loop calling `av_read_frame()` to pull packets from FFmpeg's internal buffers. It then inspects the `stream_index` and pushes the packet into either the `video_q` or `audio_q`.

3.  **Decoding (Parallel Threads)**:
    * The `video_thread` pulls `AVPacket`s from `video_q`, decodes them, and performs A/V sync.
    * The `audio_decode_thread` pulls `AVPacket`s from `audio_q`, decodes them into PCM, and pushes the raw samples to a ring buffer.

4.  **Presentation (Main Thread & SDL Audio)**:
    * The `main` thread renders video frames in response to events from the `video_thread`.
    * The internal SDL audio thread consumes PCM samples from the ring buffer to produce sound.

### **2.2. The "Push-Pull" Audio Subsystem** 🔉

A key architectural feature is the **"Push-Pull" audio model**, which is designed to eliminate audio stuttering (underruns) by decoupling decoding from playback.



* **The Producer ("Push")**: The `audio_decode_thread` is the producer. It runs proactively, pulling encoded packets from `audio_q`, decoding them into PCM data, and **pushing** this data into the shared `pcm_ringbuf`. It includes pacing logic to wait if the buffer is more than half full, preventing it from decoding excessively far ahead.

* **The Consumer ("Pull")**: The `audio_callback` function, executed by a high-priority internal SDL thread, is the consumer. It is triggered by the audio hardware on a strict, real-time schedule. Its *only* responsibility is to perform a fast `memcpy` to **pull** a small chunk of PCM data from the `pcm_ringbuf` and deliver it to the audio device.

This model ensures the audio callback is never blocked by network latency or a slow decode, making it extremely resilient.

### **2.3. A/V Synchronization Mechanism** syncing 🕒

The player uses the **audio clock as the master clock** for synchronization.

1.  **Audio Clock Update**: The `audio_decode_thread` is responsible for updating the master audio clock. After decoding a frame, it sets `state->audio_clock` to the Presentation Timestamp (PTS) of that frame, converted to seconds.
2.  **Video Sync Logic**: The `video_thread` uses this master clock to time its own frame presentation.
    * It calculates the `real_audio_clock` by taking the last known audio PTS and subtracting the duration of audio currently buffered in the `pcm_ringbuf`. This gives an accurate estimate of what the user is *currently hearing*.
    * It calculates a `delta` between its own frame's PTS and the `real_audio_clock`.
    * If `delta` is positive and small (video is slightly ahead), it calls `SDL_Delay()` to wait.
    * If `delta` is significantly negative (video is too far behind), it **drops the frame** and proceeds to decode the next one to catch up.

---

## 3. System Design Diagram
This section provides visual diagrams to illustrate the component interactions and data flow within the SSL-FFPlayer application.

`[SSL-FFPlayer System Design]`
<img src="/doc/system_design.svg" alt="SSL_FFPlayer_System_Design" width="1700"/>

OR you just need to follow this minimal version of diagram

`[SSL-FFPlayer System Design Minimal Version]`
<img src="/doc/system_design_minimal_ver.svg" alt="SSL_FFPlayer_System_Design_Minimal_Ver" width="1700"/>

## 4. Key Data Structures 🧱

* **`PlayerState` (`player.h`)**: This is the monolithic state structure for the entire application. It holds pointers to all SDL components, FFmpeg contexts, stream states, packet queues, and synchronization primitives.

* **`StreamState` (`player.h`)**: This structure encapsulates everything related to a single network connection, including the socket file descriptors, SSL context, and RTP sequence tracking variables.

* **`PacketQueue` (`AV_queue.h`)**: A thread-safe, blocking FIFO queue for `AVPacket`s. It is implemented as a linked list (`AVPacketNode`) and is protected by an `SDL_mutex` and an `SDL_cond` to manage concurrent access from the producer (demux thread) and the consumer (decode threads).
    * `packet_queue_put()`: Adds a packet to the queue and signals the condition variable.
    * `packet_queue_get()`: Waits on the condition variable until a packet is available or the queue is aborted.

---

## 5. Codebase and Build System 📂

### **5.1. Source Code Layout**

* `main.c`: Entry point and argument parsing.
* `player.c`/`.h`: High-level orchestration of initialization, shutdown, and the main event loop.
* `media_thread.c`/`.h`: Implementations for all application threads (`stream_reader_thread`, `demux_thread`, `video_thread`, `audio_decode_thread`).
* `net.c`/`.h`: Low-level networking functions, including socket creation and OpenSSL/DTLS session management.
* `AV_queue.c`/`.h`: The thread-safe `PacketQueue` implementation.
* `utility.c`/`.h`: Debugging helpers, primarily for logging RTP packet contents.

### **5.2. Build System**

The project uses a `Makefile` for compilation.

* **`make` or `make all`**: Compiles all source files into a `build/` directory and links the final executable at `build/ssl_ffplayer`.
* **`make clean`**: Removes the `build/` directory and all compiled artifacts.

The `CFLAGS` and `LDFLAGS` are automatically configured using `pkg-config` to find the necessary FFmpeg, SDL2, and OpenSSL libraries on the system.

---

## 6. Known Issues and Future Work 🚀

* **Shutdown Race Condition**: A race condition exists in the `player_cleanup` function. The `forward_sock_fd` can be closed by the main thread before the `stream_reader_thread` has finished its final `sendto()` call, leading to a "Bad file descriptor" error on exit. The cleanup sequence needs to be reordered to ensure threads are fully joined before their resources are deallocated.
* **A/V Sync at Startup**: The video can sometimes start rendering significantly ahead of the audio, causing a large initial synchronization delta. A pre-buffering or "sync-start" mechanism could be implemented where playback does not begin until both audio and video queues have reached a certain threshold.
* **Dynamic IDR Frame Request**: To improve performance over unstable networks, the player could be enhanced to send a message back to the server to request an immediate IDR (keyframe) frame when significant packet loss is detected. This would allow the video decoder to recover from corruption much more quickly.