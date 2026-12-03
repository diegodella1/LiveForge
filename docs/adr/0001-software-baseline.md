# ADR 0001 · Software pipeline for the first development build

Status: provisional.

The available Omarchy host has Qt and GStreamer, with no camera or GPU device node exposed in the development sandbox. Build an executable path first using software composition, software H.264 encoding and a 1080p30 project. The desktop and media graph share a process in this prototype. Recording, RTMP, monitoring and sources use separate GStreamer branches or pipelines. PCM is routed separately for recording and RTMP.

This provides evidence for file/fixture sources, switching, alpha composition and multiple outputs. The independent Program recorders and RTMP branch now receive PTS-preserving samples from the mixer, rebased once per output against one Program epoch shared by audio and video. Each branch has bounded queues and drains independently. The camera, file, microphone and video-only ISO paths still use separate GStreamer inter source/sink bridges. Short flash/beep trials with tuned audio buffers passed on Omarchy. The path still requires sustained measurement under load before it can support production synchronization claims. Benchmark GPU interop and move the authoritative graph outside the UI as required by G2 and the PRD. Preserve source and output boundaries when replacing the prototype transport.
