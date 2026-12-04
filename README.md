# OpenFalcon

**OpenFalcon** is a 100% clean-room, MIT-licensed open-source MiniApp runtime for smart dictionary pens and embedded Linux strip displays (such as the Youdao Dictionary Pen X3S running [OpenPenOS](https://github.com/openpenos)).

It executes `.amr` MiniApp packages (including community stores such as `PStore` and Vue 2 `nvue` applications) without extracting or redistributing any proprietary firmware binaries.

## Key Features

- **Security-Hardened QuickJS Engine (`2025-09-13`)**: Backports 2025–2026 QuickJS memory-safety fixes while seamlessly deserializing legacy QuickJS `2020-07-05` (`BC_VERSION = 1`) `.js.bin` ES modules and preserving the 64-bit `JSValue` C ABI.
- **Clean-Room Native Plugin ABI (`libJQuickBase.so` & `libjsapi_proxy.so`)**: Loads unmodified `libs/` and `libs/arm64/` `libjsapi_*.so` native extensions (`registerCModuleLoader`, `JQuick::registerAppLifecycle`, `JQuick::Looper`, `JQuick::Handler`, `JQuick::ThreadPool`, `JQuick::sp<T>`), plus built-in Falcon SDK JSAPIs (`http`, `storage`, `wifi`, `global` IME, `systemInfo`, `batteryInfo`, `volume`, `pm`).
- **GPU-Accelerated Pure-Black (`#000000`) Wayland-EGL + OpenGL ES 2.0 Strip Renderer**: Hardware-accelerated batched GLES2 renderer (`wl_gles_renderer.cpp`) with analytical SDF anti-aliased rounded rectangles/borders, cached `GL_TEXTURE_2D` glyph labels & PNG/JPEG/WebP async `libcurl` image loader, hardware scissor/SDF container clipping, **Left/Right-Hand Grip 180° display & touch rotation**, `0fps` idle sleep, built-in pure-black On-Screen Keyboard (direct pen-tip scan-to-input + tap-toggle voice input) and Power Menu overlays, and automatic `Cairo-SHM` fallback (`OPENFALCON_RENDERER=shm`).
- **On-Device OCR & Speech Integration (`openpen-aid`)**: Connects to `/run/openpen/ai.sock` for live pen-tip scan & PDM voice events, exposes `ocr`/`scan`, `asr`/`voice`, and `ai` runtime model hot-swap JSAPIs, and maps side function key gestures (single-click Back / stop recording, double-click Home, long-press Voice toggle).
- **Built-in `.amr` Package Manager & `miniapp_cli`**: Pure `zlib` `.amr` installer/uninstaller and HTTP-over-Unix-socket (`/var/run/miniapp-dbg.socket`) control tool.

## Building

### Host (`x86_64` Wayland desktop window)
```bash
make -j$(nproc)
OPENFALCON_WINDOWED=1 ./build/host/miniapp --socket /tmp/miniapp-dbg.socket
```

### Cross-Compiling for Debian Bookworm `aarch64` (RK3566 / X3S)
```bash
make -j$(nproc) \
  CROSS_COMPILE=aarch64-linux-gnu- \
  SYSROOT=/path/to/OpenPenOS/build/bookworm-sysroot
```

## License

MIT License. Bundled third-party components (`third_party/quickjs` and `third_party/vue2`) are distributed under their respective MIT licenses.
