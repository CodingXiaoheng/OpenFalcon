# OpenFalcon

**OpenFalcon** is a 100% clean-room, MIT-licensed open-source MiniApp runtime for smart dictionary pens and embedded Linux strip displays (such as the Youdao Dictionary Pen X3S running [OpenPenOS](https://github.com/openpenos)).

It executes `.amr` MiniApp packages (including community stores such as `PStore` and Vue 2 `nvue` applications) without extracting or redistributing any proprietary firmware binaries.

## Key Features

- **Security-Hardened QuickJS Engine (`2025-09-13`)**: Backports 2025–2026 QuickJS memory-safety fixes while seamlessly deserializing legacy QuickJS `2020-07-05` (`BC_VERSION = 1`) `.js.bin` ES modules and preserving the 64-bit `JSValue` C ABI.
- **Clean-Room Native Plugin ABI (`libJQuickBase.so` & `libjsapi_proxy.so`)**: Loads unmodified `libs/libjsapi_*.so` native extensions (`registerCModuleLoader`, `JQuick::Looper`, `JQuick::Handler`, `JQuick::ThreadPool`, `JQuick::sp<T>`).
- **Pure-Black (`#000000`) Wayland + Cairo Strip Renderer**: Renders Vue 2 `nvue` Flexbox trees (`div`, `text`, `image`, `scroller`, `textarea`, `canvas`) at `800×254` (`y = 113` active strip on `800×480` rotated Weston scanout), with `0fps` idle sleep and built-in pure-black On-Screen Keyboard and Power Menu overlays.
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
