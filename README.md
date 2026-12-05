# OpenFalcon

**OpenFalcon** is a 100% clean-room, MIT-licensed open-source MiniApp runtime for smart dictionary pens and embedded Linux strip displays (such as the Youdao Dictionary Pen X3S running [OpenPenOS](https://github.com/openpenos)).

It executes `.amr` MiniApp packages (including community stores such as `PStore` and Vue 2 `nvue` applications) without extracting or redistributing any proprietary firmware binaries.

## Key Features

- **Unified Multi-Platform Architecture (`openpenos` / `youdao_stock` / `host`)**: Builds either as the standalone `miniapp` runtime executable for OpenPenOS & desktop Wayland or as a drop-in `libfalcon.so` (`OF_PLATFORM=youdao_stock`, `OF_GLIBC_COMPAT_229=ON`) that coexists directly on stock Youdao Dictionary Pen firmware (e.g. P5 / X7 Pro) alongside `libjsapi_export.so` and OEM hardware daemons.
- **Security-Hardened QuickJS Engine (`2025-09-13`)**: Backports 2025–2026 QuickJS memory-safety fixes while seamlessly deserializing legacy QuickJS `2020-07-05` (`BC_VERSION = 1`) `.js.bin` ES modules and preserving the 64-bit `JSValue` C ABI.
- **Clean-Room Native Plugin ABI (`libJQuickBase.so`, `libjsapi_proxy.so`, `libfalcon.so`)**: Loads unmodified system & per-app `libjsapi_*.so` native extensions with `RTLD_LOCAL` symbol isolation (`JQuick::ObjectTemplate`, `JQuick::Json`, `JQuick::IotPackageManager`, `JQuick::Looper`, `JQuick::Handler`, `JQuick::ThreadPool`, `JQuick::sp<T>`), plus built-in Falcon SDK JSAPIs.
- **GPU-Accelerated Pure-Black (`#000000`) Wayland-EGL + OpenGL ES 2.0 Strip Renderer**: Hardware-accelerated batched GLES2 renderer (`wl_gles_renderer.cpp`) with analytical SDF anti-aliased rounded rectangles/borders, `background-image` & `<slider>` carousel support, W3C `z-index` stacking contexts, cached `GL_TEXTURE_2D` glyph labels & PNG/JPEG/WebP async `libcurl` image loader, **Left/Right-Hand Grip 180° display & touch rotation**, `0fps` idle sleep, and automatic `Cairo-SHM` fallback (`OPENFALCON_RENDERER=shm`).
- **On-Device OCR & Speech Integration (`openpen-aid`)**: Connects to `/run/openpen/ai.sock` on OpenPenOS for live pen-tip scan & PDM voice events, and delegates directly to stock hardware JSAPIs when built with `OF_PLATFORM=youdao_stock`.
- **Built-in `.amr` Package Manager & `miniapp_cli`**: Pure `zlib` `.amr` installer/uninstaller (with stock A/B slot `packages.json` read-only compatibility) and HTTP-over-Unix-socket (`/var/run/miniapp-dbg.socket`) control tool.

## Building

OpenFalcon uses CMake (`CMakeLists.txt`) with a compatibility `Makefile` wrapper supporting three target profiles:

### 1. Host (`x86_64` Wayland desktop window)
```bash
make -j$(nproc)
OPENFALCON_WINDOWED=1 ./build/host/miniapp --socket /tmp/miniapp-dbg.socket
```

### 2. OpenPenOS (`aarch64` Debian Bookworm sysroot)
```bash
make -j$(nproc) \
  CROSS_COMPILE=aarch64-linux-gnu- \
  SYSROOT=/path/to/OpenPenOS/build/bookworm-sysroot
```

### 3. Stock Youdao OS Drop-In `libfalcon.so` (`aarch64` Buildroot `glibc 2.29` sysroot)
```bash
make p5-stock -j$(nproc) \
  P5_SYSROOT=/path/to/OpenPenOS/build/p5-sysroot
```

## License

MIT License. Bundled third-party components (`third_party/quickjs` and `third_party/vue2`) are distributed under their respective MIT licenses.
