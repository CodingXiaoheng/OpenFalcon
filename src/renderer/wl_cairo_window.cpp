// SPDX-License-Identifier: MIT
#include "openfalcon/renderer.h"
#include "xdg-shell-client-protocol.h"

#include <wayland-client.h>
#include <jpeglib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <mutex>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace openfalcon {

namespace {

int64_t monotonicMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL + ts.tv_nsec / 1000000LL;
}

size_t nextUtf8(const std::string &s, size_t pos) {
    if (pos >= s.size()) return s.size();
    unsigned char c = static_cast<unsigned char>(s[pos]);
    if (c < 0x80) return pos + 1;
    if ((c & 0xE0) == 0xC0) return std::min(s.size(), pos + 2);
    if ((c & 0xF0) == 0xE0) return std::min(s.size(), pos + 3);
    if ((c & 0xF8) == 0xF0) return std::min(s.size(), pos + 4);
    return pos + 1;
}

void popLastUtf8(std::string &s) {
    if (s.empty()) return;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
        --i;
    }
    s.erase(i);
}

void roundedRectPath(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (w <= 0 || h <= 0) return;
    r = std::clamp(r, 0.0, std::min(w, h) * 0.5);
    if (r <= 0.5) {
        cairo_rectangle(cr, x, y, w, h);
        return;
    }
    const double deg = M_PI / 180.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -90 * deg, 0 * deg);
    cairo_arc(cr, x + w - r, y + h - r, r, 0 * deg, 90 * deg);
    cairo_arc(cr, x + r, y + h - r, r, 90 * deg, 180 * deg);
    cairo_arc(cr, x + r, y + r, r, 180 * deg, 270 * deg);
    cairo_close_path(cr);
}

std::vector<uint8_t> decodeBase64(const std::string &in) {
    static const int8_t T[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve(in.size() * 3 / 4);
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        int d = T[c];
        if (d == -1) {
            if (c == '=') break;
            continue;
        }
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

struct MemPngReader {
    const uint8_t *data;
    size_t size;
    size_t pos;
};

cairo_status_t pngReadFromMem(void *closure, unsigned char *out, unsigned int length) {
    auto *r = static_cast<MemPngReader *>(closure);
    if (r->pos + length > r->size) return CAIRO_STATUS_READ_ERROR;
    memcpy(out, r->data + r->pos, length);
    r->pos += length;
    return CAIRO_STATUS_SUCCESS;
}

cairo_surface_t *loadJpegFromMemory(const uint8_t *buf, size_t len) {
    struct jpeg_decompress_struct cinfo{};
    struct jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, buf, static_cast<unsigned long>(len));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return nullptr;
    }
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    int w = static_cast<int>(cinfo.output_width);
    int h = static_cast<int>(cinfo.output_height);
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    unsigned char *dst = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);
    std::vector<unsigned char> row(static_cast<size_t>(w) * 3);
    while (cinfo.output_scanline < cinfo.output_height) {
        int y = static_cast<int>(cinfo.output_scanline);
        unsigned char *rowp = row.data();
        jpeg_read_scanlines(&cinfo, &rowp, 1);
        uint32_t *px = reinterpret_cast<uint32_t *>(dst + y * stride);
        for (int x = 0; x < w; ++x) {
            uint8_t r = row[x * 3 + 0];
            uint8_t g = row[x * 3 + 1];
            uint8_t b = row[x * 3 + 2];
            px[x] = (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) |
                    (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        }
    }
    cairo_surface_mark_dirty(surf);
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return surf;
}

cairo_surface_t *loadJpegFromFile(const std::string &path) {
    FILE *fp = fopen(path.c_str(), "rb");
    if (!fp) return nullptr;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 32 * 1024 * 1024) {
        fclose(fp);
        return nullptr;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    size_t rd = fread(buf.data(), 1, buf.size(), fp);
    fclose(fp);
    if (rd != buf.size()) return nullptr;
    return loadJpegFromMemory(buf.data(), buf.size());
}

cairo_surface_t *loadImageFileAuto(const std::string &path) {
    FILE *fp = fopen(path.c_str(), "rb");
    if (!fp) return nullptr;
    unsigned char hdr[8] = {0};
    size_t rd = fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);
    if (rd < 4) return nullptr;
    // PNG magic
    if (hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G') {
        cairo_surface_t *s = cairo_image_surface_create_from_png(path.c_str());
        if (s && cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) return s;
        if (s) cairo_surface_destroy(s);
        return nullptr;
    }
    // JPEG magic
    if (hdr[0] == 0xFF && hdr[1] == 0xD8) {
        return loadJpegFromFile(path);
    }
    return nullptr;
}

uint64_t fnv1a64(const std::string &s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

struct DownloadJob {
    std::string url;
    std::string cachePath;
    WlCairoWindow::AsyncWakeCallback wake;
};

void *downloadImageWorker(void *arg) {
    auto *job = static_cast<DownloadJob *>(arg);
    mkdir("/tmp/of_img_cache", 0755);
    std::string tmpPath = job->cachePath + ".part";
    // Safe fork/exec via curl without shell expansion; pass URL after '--'
    std::string escapedUrl;
    for (char c : job->url) {
        if (c == '\'' || c == '\\' || c == '`' || c == '$' || c == '"' || c == ' ') continue;
        escapedUrl.push_back(c);
    }
    if (!escapedUrl.empty()) {
        std::string cmd = "curl -sL --max-time 8 -o '" + tmpPath + "' -- '" + escapedUrl + "' 2>/dev/null";
        if (system(cmd.c_str()) == 0) {
            rename(tmpPath.c_str(), job->cachePath.c_str());
        } else {
            unlink(tmpPath.c_str());
        }
    }
    if (job->wake) job->wake();
    delete job;
    return nullptr;
}

// Wayland C callbacks
void bufferRelease(void *data, struct wl_buffer * /*wl_buffer*/) {
    auto *buf = static_cast<ShmBuffer *>(data);
    buf->busy = false;
}

const struct wl_buffer_listener kBufferListener = {
    bufferRelease,
};

void wmBasePing(void * /*data*/, struct xdg_wm_base *wm_base, uint32_t serial) {
    xdg_wm_base_pong(wm_base, serial);
}

const struct xdg_wm_base_listener kWmBaseListener = {
    wmBasePing,
};

void xdgSurfaceConfigure(void *data, struct xdg_surface *xdg_surface, uint32_t serial) {
    xdg_surface_ack_configure(xdg_surface, serial);
    auto *win = static_cast<WlCairoWindow *>(data);
    win->setConfigured(true);
}

const struct xdg_surface_listener kXdgSurfaceListener = {
    xdgSurfaceConfigure,
};

void xdgToplevelConfigure(void * /*data*/, struct xdg_toplevel * /*toplevel*/,
                          int32_t /*w*/, int32_t /*h*/, struct wl_array * /*states*/) {}
void xdgToplevelClose(void * /*data*/, struct xdg_toplevel * /*toplevel*/) {}
void xdgToplevelConfigureBounds(void * /*data*/, struct xdg_toplevel * /*toplevel*/, int32_t, int32_t) {}
void xdgToplevelWmCapabilities(void * /*data*/, struct xdg_toplevel * /*toplevel*/, struct wl_array *) {}

const struct xdg_toplevel_listener kXdgToplevelListener = {
    xdgToplevelConfigure,
    xdgToplevelClose,
    xdgToplevelConfigureBounds,
    xdgToplevelWmCapabilities,
};

void pointerEnter(void *data, struct wl_pointer *, uint32_t, struct wl_surface *,
                  wl_fixed_t sx, wl_fixed_t sy) {
    auto *win = static_cast<WlCairoWindow *>(data);
    win->onSurfaceInput(TouchPhase::Move, wl_fixed_to_double(sx), wl_fixed_to_double(sy));
}
void pointerLeave(void *, struct wl_pointer *, uint32_t, struct wl_surface *) {}
void pointerMotion(void *data, struct wl_pointer *, uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    auto *win = static_cast<WlCairoWindow *>(data);
    win->onSurfaceInput(TouchPhase::Move, wl_fixed_to_double(sx), wl_fixed_to_double(sy));
}
void pointerButton(void *data, struct wl_pointer *, uint32_t, uint32_t, uint32_t button, uint32_t state) {
    if (button != BTN_LEFT) return;
    auto *win = static_cast<WlCairoWindow *>(data);
    win->onSurfaceInput(state == WL_POINTER_BUTTON_STATE_PRESSED ? TouchPhase::Down : TouchPhase::Up,
                        -9999.0, -9999.0);
}
void pointerAxis(void *, struct wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {}
void pointerFrame(void *, struct wl_pointer *) {}
void pointerAxisSource(void *, struct wl_pointer *, uint32_t) {}
void pointerAxisStop(void *, struct wl_pointer *, uint32_t, uint32_t) {}
void pointerAxisDiscrete(void *, struct wl_pointer *, uint32_t, int32_t) {}

const struct wl_pointer_listener kPointerListener = {
    pointerEnter, pointerLeave, pointerMotion, pointerButton,
    pointerAxis, pointerFrame, pointerAxisSource, pointerAxisStop, pointerAxisDiscrete
};

struct TouchTracker {
    int32_t activeId = -1;
    double lastX = 0.0;
    double lastY = 0.0;
};
static TouchTracker g_touch;

void touchDown(void *data, struct wl_touch *, uint32_t, uint32_t, struct wl_surface *,
               int32_t id, wl_fixed_t x, wl_fixed_t y) {
    if (g_touch.activeId != -1 && g_touch.activeId != id) return;
    g_touch.activeId = id;
    g_touch.lastX = wl_fixed_to_double(x);
    g_touch.lastY = wl_fixed_to_double(y);
    static_cast<WlCairoWindow *>(data)->onSurfaceInput(TouchPhase::Down, g_touch.lastX, g_touch.lastY);
}

void touchUp(void *data, struct wl_touch *, uint32_t, uint32_t, int32_t id) {
    if (id != g_touch.activeId) return;
    g_touch.activeId = -1;
    static_cast<WlCairoWindow *>(data)->onSurfaceInput(TouchPhase::Up, g_touch.lastX, g_touch.lastY);
}

void touchMotion(void *data, struct wl_touch *, uint32_t, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    if (id != g_touch.activeId) return;
    g_touch.lastX = wl_fixed_to_double(x);
    g_touch.lastY = wl_fixed_to_double(y);
    static_cast<WlCairoWindow *>(data)->onSurfaceInput(TouchPhase::Move, g_touch.lastX, g_touch.lastY);
}

void touchFrame(void *, struct wl_touch *) {}
void touchCancel(void *data, struct wl_touch *) {
    if (g_touch.activeId != -1) {
        g_touch.activeId = -1;
        static_cast<WlCairoWindow *>(data)->onSurfaceInput(TouchPhase::Up, g_touch.lastX, g_touch.lastY);
    }
}
void touchShape(void *, struct wl_touch *, int32_t, wl_fixed_t, wl_fixed_t) {}
void touchOrientation(void *, struct wl_touch *, int32_t, wl_fixed_t) {}

const struct wl_touch_listener kTouchListener = {
    touchDown, touchUp, touchMotion, touchFrame, touchCancel, touchShape, touchOrientation
};

void seatCapabilities(void *data, struct wl_seat *, uint32_t caps) {
    static_cast<WlCairoWindow *>(data)->onSeatCapabilities(caps);
}
void seatName(void *, struct wl_seat *, const char *) {}

const struct wl_seat_listener kSeatListener = {
    seatCapabilities, seatName
};

void registryGlobal(void *data, struct wl_registry *, uint32_t name, const char *iface, uint32_t version) {
    static_cast<WlCairoWindow *>(data)->onGlobal(name, iface, version);
}
void registryGlobalRemove(void *, struct wl_registry *, uint32_t) {}

const struct wl_registry_listener kRegistryListener = {
    registryGlobal, registryGlobalRemove
};

} // namespace

WlCairoWindow::WlCairoWindow() {
    mMeasureSurface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
    mMeasureCr = cairo_create(mMeasureSurface);
}

WlCairoWindow::~WlCairoWindow() {
    shutdown();
    trimImageCache();
    if (mMeasureCr) cairo_destroy(mMeasureCr);
    if (mMeasureSurface) cairo_surface_destroy(mMeasureSurface);
}

void WlCairoWindow::onGlobal(uint32_t name, const char *interface, uint32_t version) {
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        mCompositor = static_cast<wl_compositor *>(
            wl_registry_bind(mRegistry, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        mShm = static_cast<wl_shm *>(
            wl_registry_bind(mRegistry, name, &wl_shm_interface, 1));
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        mWmBase = static_cast<xdg_wm_base *>(
            wl_registry_bind(mRegistry, name, &xdg_wm_base_interface, std::min(version, 2u)));
        xdg_wm_base_add_listener(mWmBase, &kWmBaseListener, this);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        mSeat = static_cast<wl_seat *>(
            wl_registry_bind(mRegistry, name, &wl_seat_interface, std::min(version, 5u)));
        wl_seat_add_listener(mSeat, &kSeatListener, this);
    }
}

void WlCairoWindow::onSeatCapabilities(uint32_t caps) {
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !mTouch) {
        mTouch = wl_seat_get_touch(mSeat);
        wl_touch_add_listener(mTouch, &kTouchListener, this);
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !mPointer) {
        mPointer = wl_seat_get_pointer(mSeat);
        wl_pointer_add_listener(mPointer, &kPointerListener, this);
    }
}

void WlCairoWindow::onSurfaceInput(TouchPhase phase, double sx, double sy) {
    if (sx > -9000.0) {
        mPointerX = sx;
        mPointerY = sy;
    } else {
        sx = mPointerX;
        sy = mPointerY;
        if (phase == TouchPhase::Down) mPointerDown = true;
        else if (phase == TouchPhase::Up) mPointerDown = false;
    }
    if (phase == TouchPhase::Move && sx > -9000.0 && g_touch.activeId == -1 && !mPointerDown) {
        return; // hover without button/touch held
    }

    float lx = static_cast<float>(sx);
    float ly = static_cast<float>(sy) - static_cast<float>(mStripMode ? mOffsetY : 0);
    lx = std::clamp(lx, 0.0f, static_cast<float>(mLogicalW - 1));
    ly = std::clamp(ly, 0.0f, static_cast<float>(mLogicalH - 1));

    if (mPowerMenu.active) {
        handlePowerMenuTouch(phase, lx, ly);
        return;
    }
    if (mIme.active) {
        handleImeTouch(phase, lx, ly);
        return;
    }
    if (mTouchCb) {
        mTouchCb(phase, lx, ly);
    }
}

bool WlCairoWindow::createShmBuffer(ShmBuffer &buf, int w, int h) {
    buf.width = w;
    buf.height = h;
    buf.stride = w * 4;
    buf.size = static_cast<size_t>(buf.stride) * static_cast<size_t>(h);

    int fd = memfd_create("openfalcon-shm", MFD_CLOEXEC);
    if (fd < 0) return false;
    if (ftruncate(fd, static_cast<off_t>(buf.size)) != 0) {
        close(fd);
        return false;
    }
    buf.data = mmap(nullptr, buf.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (buf.data == MAP_FAILED) {
        buf.data = nullptr;
        close(fd);
        return false;
    }
    memset(buf.data, 0, buf.size);

    struct wl_shm_pool *pool = wl_shm_create_pool(mShm, fd, static_cast<int32_t>(buf.size));
    buf.buffer = wl_shm_pool_create_buffer(pool, 0, w, h, buf.stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    wl_buffer_add_listener(buf.buffer, &kBufferListener, &buf);
    buf.cairoSurface = cairo_image_surface_create_for_data(
        static_cast<unsigned char *>(buf.data), CAIRO_FORMAT_ARGB32, w, h, buf.stride);
    return true;
}

void WlCairoWindow::destroyShmBuffer(ShmBuffer &buf) {
    if (buf.cairoSurface) {
        cairo_surface_destroy(buf.cairoSurface);
        buf.cairoSurface = nullptr;
    }
    if (buf.buffer) {
        wl_buffer_destroy(buf.buffer);
        buf.buffer = nullptr;
    }
    if (buf.data) {
        munmap(buf.data, buf.size);
        buf.data = nullptr;
    }
}

bool WlCairoWindow::init(bool x3sStripMode, int logicalW, int logicalH, int stripOffsetY) {
    mStripMode = x3sStripMode;
    mLogicalW = logicalW;
    mLogicalH = logicalH;
    mOffsetY = x3sStripMode ? stripOffsetY : 0;
    mBufW = logicalW;
    mBufH = x3sStripMode ? 480 : logicalH;

    mDisplay = wl_display_connect(nullptr);
    if (!mDisplay) {
        fprintf(stderr, "[OpenFalcon] Failed to connect to Wayland display (XDG_RUNTIME_DIR=%s)\n",
                getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "(unset)");
        return false;
    }

    mRegistry = wl_display_get_registry(mDisplay);
    wl_registry_add_listener(mRegistry, &kRegistryListener, this);
    wl_display_roundtrip(mDisplay);
    wl_display_roundtrip(mDisplay);

    if (!mCompositor || !mShm || !mWmBase) {
        fprintf(stderr, "[OpenFalcon] Missing Wayland globals (compositor=%p shm=%p wm_base=%p)\n",
                (void *)mCompositor, (void *)mShm, (void *)mWmBase);
        return false;
    }

    if (!createShmBuffer(mBuffers[0], mBufW, mBufH) ||
        !createShmBuffer(mBuffers[1], mBufW, mBufH)) {
        return false;
    }

    mSurface = wl_compositor_create_surface(mCompositor);
    mXdgSurface = xdg_wm_base_get_xdg_surface(mWmBase, mSurface);
    xdg_surface_add_listener(mXdgSurface, &kXdgSurfaceListener, this);
    mXdgToplevel = xdg_surface_get_toplevel(mXdgSurface);
    xdg_toplevel_add_listener(mXdgToplevel, &kXdgToplevelListener, this);
    xdg_toplevel_set_title(mXdgToplevel, "OpenFalcon MiniApp");
    xdg_toplevel_set_app_id(mXdgToplevel, "org.openpenos.openfalcon");

    if (mStripMode) {
        xdg_toplevel_set_fullscreen(mXdgToplevel, nullptr);
    }

    // Mark entire surface opaque so Weston skips alpha blending
    struct wl_region *region = wl_compositor_create_region(mCompositor);
    wl_region_add(region, 0, 0, mBufW, mBufH);
    wl_surface_set_opaque_region(mSurface, region);
    wl_region_destroy(region);

    wl_surface_commit(mSurface);
    while (!mConfigured && wl_display_roundtrip(mDisplay) != -1) {}
    return mConfigured;
}

void WlCairoWindow::shutdown() {
    destroyShmBuffer(mBuffers[0]);
    destroyShmBuffer(mBuffers[1]);
    if (mTouch) { wl_touch_destroy(mTouch); mTouch = nullptr; }
    if (mPointer) { wl_pointer_destroy(mPointer); mPointer = nullptr; }
    if (mSeat) { wl_seat_destroy(mSeat); mSeat = nullptr; }
    if (mXdgToplevel) { xdg_toplevel_destroy(mXdgToplevel); mXdgToplevel = nullptr; }
    if (mXdgSurface) { xdg_surface_destroy(mXdgSurface); mXdgSurface = nullptr; }
    if (mSurface) { wl_surface_destroy(mSurface); mSurface = nullptr; }
    if (mWmBase) { xdg_wm_base_destroy(mWmBase); mWmBase = nullptr; }
    if (mShm) { wl_shm_destroy(mShm); mShm = nullptr; }
    if (mCompositor) { wl_compositor_destroy(mCompositor); mCompositor = nullptr; }
    if (mRegistry) { wl_registry_destroy(mRegistry); mRegistry = nullptr; }
    if (mDisplay) { wl_display_disconnect(mDisplay); mDisplay = nullptr; }
}

int WlCairoWindow::getDisplayFd() const {
    return mDisplay ? wl_display_get_fd(mDisplay) : -1;
}

bool WlCairoWindow::dispatchPending() {
    if (!mDisplay) return false;
    if (wl_display_dispatch_pending(mDisplay) < 0) return false;
    if (wl_display_prepare_read(mDisplay) == 0) {
        wl_display_read_events(mDisplay);
    }
    return wl_display_dispatch_pending(mDisplay) >= 0;
}

void WlCairoWindow::flush() {
    if (mDisplay) wl_display_flush(mDisplay);
}

void WlCairoWindow::setAppWorkspace(const std::string &workspaceDir) {
    mWorkspaceDir = workspaceDir;
}

void WlCairoWindow::showToast(const std::string &msg, int64_t durationMs) {
    mToast.text = msg;
    mToast.expireMs = monotonicMs() + std::max<int64_t>(500, durationMs);
    mDirty = true;
}

int64_t WlCairoWindow::checkTimers(int64_t nowMs) {
    if (!mToast.text.empty()) {
        if (nowMs >= mToast.expireMs) {
            mToast.text.clear();
            mToast.expireMs = 0;
            mDirty = true;
        } else {
            return mToast.expireMs - nowMs;
        }
    }
    return -1;
}

void WlCairoWindow::trimImageCache() {
    for (auto &kv : mImageCache) {
        if (kv.second) cairo_surface_destroy(kv.second);
    }
    mImageCache.clear();
}

cairo_surface_t *WlCairoWindow::resolveImageSurface(const std::string &src, DomNode *ownerNode) {
    if (src.empty()) return nullptr;
    auto it = mImageCache.find(src);
    if (it != mImageCache.end()) {
        cairo_surface_t *cached = it->second;
        if (cached && ownerNode && !ownerNode->attrs.count("__natW")) {
            ownerNode->attrs["__natW"] = std::to_string(cairo_image_surface_get_width(cached));
            ownerNode->attrs["__natH"] = std::to_string(cairo_image_surface_get_height(cached));
        }
        return cached;
    }

    cairo_surface_t *loaded = nullptr;
    if (src.rfind("data:image/", 0) == 0) {
        size_t comma = src.find(',');
        if (comma != std::string::npos) {
            std::vector<uint8_t> raw = decodeBase64(src.substr(comma + 1));
            if (raw.size() > 8) {
                if (raw[0] == 0x89 && raw[1] == 'P') {
                    MemPngReader rdr{raw.data(), raw.size(), 0};
                    cairo_surface_t *s = cairo_image_surface_create_from_png_stream(pngReadFromMem, &rdr);
                    if (s && cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) loaded = s;
                    else if (s) cairo_surface_destroy(s);
                } else if (raw[0] == 0xFF && raw[1] == 0xD8) {
                    loaded = loadJpegFromMemory(raw.data(), raw.size());
                }
            }
        }
    } else if (src.rfind("http://", 0) == 0 || src.rfind("https://", 0) == 0) {
        char buf[128];
        snprintf(buf, sizeof(buf), "/tmp/of_img_cache/%016llx.img",
                 static_cast<unsigned long long>(fnv1a64(src)));
        std::string cacheFile(buf);
        struct stat st{};
        if (stat(cacheFile.c_str(), &st) == 0 && st.st_size > 16) {
            loaded = loadImageFileAuto(cacheFile);
            mPendingDownloads.erase(src);
        } else if (!mPendingDownloads[src]) {
            mPendingDownloads[src] = true;
            auto *job = new DownloadJob{src, cacheFile, mAsyncWakeCb};
            pthread_t th;
            if (pthread_create(&th, nullptr, downloadImageWorker, job) == 0) {
                pthread_detach(th);
            } else {
                delete job;
            }
            return nullptr;
        }
    } else {
        std::string localPath = src;
        if (localPath.rfind("file://", 0) == 0) {
            localPath = localPath.substr(7);
        } else if (localPath.rfind("falcon://", 0) == 0) {
            std::string rel = localPath.substr(9);
            while (!rel.empty() && rel[0] == '/') rel.erase(0, 1);
            localPath = mWorkspaceDir + "/" + rel;
        } else if (!localPath.empty() && localPath[0] != '/') {
            if (localPath.rfind("./", 0) == 0) localPath.erase(0, 2);
            localPath = mWorkspaceDir + "/" + localPath;
        }
        loaded = loadImageFileAuto(localPath);
    }

    if (loaded) {
        if (mImageCache.size() >= 96) {
            trimImageCache();
        }
        mImageCache[src] = loaded;
        if (ownerNode) {
            ownerNode->attrs["__natW"] = std::to_string(cairo_image_surface_get_width(loaded));
            ownerNode->attrs["__natH"] = std::to_string(cairo_image_surface_get_height(loaded));
        }
    }
    return loaded;
}

void WlCairoWindow::paintNode(cairo_t *cr, DomNode *node) {
    if (!node || node->style.displayNone || node->tag == "#comment") return;
    const LayoutBox &box = node->layout;
    const ComputedStyle &st = node->style;
    if (box.w <= 0.1f || box.h <= 0.1f || st.opacity <= 0.002f) return;

    bool useGroup = st.opacity < 0.995f;
    cairo_save(cr);
    if (st.position == PositionType::Fixed) {
        // Reset transform to logical viewport origin for position: fixed
        cairo_identity_matrix(cr);
        cairo_translate(cr, 0.0, mStripMode ? mOffsetY : 0.0);
    }
    cairo_translate(cr, box.x, box.y);
    if (useGroup) cairo_push_group(cr);

    // Background
    if (st.backgroundColor.isVisible()) {
        roundedRectPath(cr, 0, 0, box.w, box.h, st.borderRadius);
        cairo_set_source_rgba(cr, st.backgroundColor.r, st.backgroundColor.g,
                              st.backgroundColor.b, st.backgroundColor.a);
        cairo_fill(cr);
    }

    // Clip when overflow:hidden, scrollable, or rounded corners with children
    bool doClip = st.overflowHidden || node->isScrollable() ||
                  (st.borderRadius > 0.5f && (!node->children.empty() || node->tag == "image"));
    if (doClip) {
        cairo_save(cr);
        roundedRectPath(cr, 0, 0, box.w, box.h, st.borderRadius);
        cairo_clip(cr);
    }

    // Content rendering by tag
    if (node->tag == "image" || node->tag == "img") {
        std::string src = node->attrs.count("src") ? node->attrs.at("src") : "";
        cairo_surface_t *img = resolveImageSurface(src, node);
        if (img) {
            int iw = cairo_image_surface_get_width(img);
            int ih = cairo_image_surface_get_height(img);
            if (iw > 0 && ih > 0) {
                std::string resize = node->attrs.count("resize") ? node->attrs.at("resize")
                                   : (node->attrs.count("mode") ? node->attrs.at("mode") : "contain");
                double sx = box.w / static_cast<double>(iw);
                double sy = box.h / static_cast<double>(ih);
                double dx = 0.0, dy = 0.0;
                if (resize == "cover" || resize == "aspectFill") {
                    double sc = std::max(sx, sy);
                    dx = (box.w - iw * sc) * 0.5;
                    dy = (box.h - ih * sc) * 0.5;
                    sx = sy = sc;
                } else if (resize != "stretch" && resize != "scaleToFill") {
                    double sc = std::min(sx, sy);
                    dx = (box.w - iw * sc) * 0.5;
                    dy = (box.h - ih * sc) * 0.5;
                    sx = sy = sc;
                }
                cairo_save(cr);
                cairo_translate(cr, dx, dy);
                cairo_scale(cr, sx, sy);
                cairo_set_source_surface(cr, img, 0, 0);
                cairo_paint(cr);
                cairo_restore(cr);
            }
        }
    } else if (node->tag == "canvas" && node->canvasSurface) {
        int cw = cairo_image_surface_get_width(node->canvasSurface);
        int ch = cairo_image_surface_get_height(node->canvasSurface);
        if (cw > 0 && ch > 0) {
            cairo_save(cr);
            cairo_scale(cr, box.w / cw, box.h / ch);
            cairo_set_source_surface(cr, node->canvasSurface, 0, 0);
            cairo_paint(cr);
            cairo_restore(cr);
        }
    } else if (node->tag == "#text" || node->tag == "text" || node->tag == "richtext" ||
               node->tag == "input" || node->tag == "textarea") {
        std::string txt;
        ColorRGBA col = st.color;
        if (node->tag == "input" || node->tag == "textarea") {
            txt = node->attrs.count("value") ? node->attrs.at("value") : "";
            if (txt.empty() && node->attrs.count("placeholder")) {
                txt = node->attrs.at("placeholder");
                col = ColorRGBA{0.52f, 0.53f, 0.56f, 1.0f};
            }
        } else {
            txt = node->collectText();
        }

        if (!txt.empty()) {
            float padL = st.paddingLeft.resolve(box.w, mLogicalW, mLogicalH);
            float padR = st.paddingRight.resolve(box.w, mLogicalW, mLogicalH);
            float padT = st.paddingTop.resolve(box.w, mLogicalW, mLogicalH);
            if (std::isnan(padL)) padL = 0;
            if (std::isnan(padR)) padR = 0;
            if (std::isnan(padT)) padT = 0;
            padL += st.borderLeftWidth;
            padR += st.borderRightWidth;
            padT += st.borderTopWidth;

            float availW = std::max(1.0f, box.w - padL - padR);
            float lineH = st.lineHeight > 0.0f
                              ? (st.lineHeight <= 4.0f ? st.fontSize * st.lineHeight : st.lineHeight)
                              : std::round(st.fontSize * 1.32f);

            cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL,
                                   st.fontWeight >= 600 ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, st.fontSize);
            cairo_font_extents_t fext{};
            cairo_font_extents(cr, &fext);
            cairo_set_source_rgba(cr, col.r, col.g, col.b, col.a);

            // Split into visual wrapped lines
            std::vector<std::string> drawLines;
            size_t lineStart = 0;
            while (lineStart <= txt.size()) {
                size_t nl = txt.find('\n', lineStart);
                std::string para = (nl == std::string::npos) ? txt.substr(lineStart)
                                                             : txt.substr(lineStart, nl - lineStart);
                if (para.empty()) {
                    drawLines.emplace_back("");
                } else {
                    size_t pos = 0;
                    while (pos < para.size()) {
                        size_t cur = pos;
                        size_t lastFit = pos;
                        while (cur < para.size()) {
                            size_t nxt = nextUtf8(para, cur);
                            std::string sub = para.substr(pos, nxt - pos);
                            cairo_text_extents_t ext{};
                            cairo_text_extents(cr, sub.c_str(), &ext);
                            double w = ext.x_advance > 0 ? ext.x_advance : ext.width;
                            if (w > availW + 1.5 && cur > pos) break;
                            lastFit = nxt;
                            cur = nxt;
                        }
                        if (lastFit == pos) lastFit = nextUtf8(para, pos);
                        drawLines.push_back(para.substr(pos, lastFit - pos));
                        pos = lastFit;
                        if (st.maxLines > 0 && static_cast<int>(drawLines.size()) >= st.maxLines) {
                            if (pos < para.size() || nl != std::string::npos) {
                                if (!drawLines.back().empty()) {
                                    popLastUtf8(drawLines.back());
                                    drawLines.back() += "…";
                                }
                            }
                            break;
                        }
                    }
                }
                if (st.maxLines > 0 && static_cast<int>(drawLines.size()) >= st.maxLines) break;
                if (nl == std::string::npos) break;
                lineStart = nl + 1;
            }

            float totalTextH = static_cast<float>(drawLines.size()) * lineH;
            float baseTop = padT;
            if (drawLines.size() == 1 && box.h > totalTextH + padT) {
                baseTop = std::max(padT, (box.h - lineH) * 0.5f);
            }

            for (size_t i = 0; i < drawLines.size(); ++i) {
                const std::string &ln = drawLines[i];
                if (ln.empty()) continue;
                cairo_text_extents_t ext{};
                cairo_text_extents(cr, ln.c_str(), &ext);
                double tw = ext.x_advance > 0 ? ext.x_advance : ext.width;
                double tx = padL;
                if (st.textAlign == TextAlign::Center) {
                    tx = padL + std::max(0.0, (availW - tw) * 0.5);
                } else if (st.textAlign == TextAlign::Right) {
                    tx = padL + std::max(0.0, availW - tw);
                }
                double ty = baseTop + i * lineH + (lineH + fext.ascent - fext.descent) * 0.5;
                cairo_move_to(cr, tx, ty);
                cairo_show_text(cr, ln.c_str());
            }
        }
    }

    // Children (with scroll offset if <scroller> / <list>)
    if (node->tag != "text") {
        cairo_save(cr);
        if (node->isScrollable()) {
            cairo_translate(cr, -node->scrollX, -node->scrollY);
        }
        for (DomNode *ch : node->children) {
            if (ch->tag == "#text" && node->children.size() > 1) {
                bool wsOnly = true;
                for (char c : ch->text) {
                    if (!std::isspace(static_cast<unsigned char>(c))) { wsOnly = false; break; }
                }
                if (wsOnly) continue;
            }
            paintNode(cr, ch);
        }
        cairo_restore(cr);

        // Subtle dark-mode scrollbar thumb for vertical scrollers
        if (node->isScrollable() && node->layout.contentH > box.h + 4.0f) {
            float ratio = box.h / node->layout.contentH;
            float thumbH = std::max(18.0f, box.h * ratio);
            float maxScroll = node->layout.contentH - box.h;
            float thumbY = (maxScroll > 0.0f) ? (node->scrollY / maxScroll) * (box.h - thumbH) : 0.0f;
            roundedRectPath(cr, box.w - 4.0, thumbY + 2.0, 2.5, std::max(8.0f, thumbH - 4.0f), 1.25);
            cairo_set_source_rgba(cr, 0.55, 0.56, 0.60, 0.45);
            cairo_fill(cr);
        }
    }

    if (doClip) {
        cairo_restore(cr);
    }

    // Borders
    if (st.borderColor.isVisible()) {
        float bw = std::max({st.borderTopWidth, st.borderRightWidth, st.borderBottomWidth, st.borderLeftWidth});
        if (bw > 0.1f) {
            cairo_set_source_rgba(cr, st.borderColor.r, st.borderColor.g,
                                  st.borderColor.b, st.borderColor.a);
            cairo_set_line_width(cr, bw);
            if (st.borderTopWidth > 0 && st.borderRightWidth > 0 &&
                st.borderBottomWidth > 0 && st.borderLeftWidth > 0) {
                roundedRectPath(cr, bw * 0.5, bw * 0.5, box.w - bw, box.h - bw,
                                std::max(0.0f, st.borderRadius - bw * 0.5f));
                cairo_stroke(cr);
            } else {
                if (st.borderTopWidth > 0) {
                    cairo_set_line_width(cr, st.borderTopWidth);
                    cairo_move_to(cr, 0, st.borderTopWidth * 0.5);
                    cairo_line_to(cr, box.w, st.borderTopWidth * 0.5);
                    cairo_stroke(cr);
                }
                if (st.borderBottomWidth > 0) {
                    cairo_set_line_width(cr, st.borderBottomWidth);
                    cairo_move_to(cr, 0, box.h - st.borderBottomWidth * 0.5);
                    cairo_line_to(cr, box.w, box.h - st.borderBottomWidth * 0.5);
                    cairo_stroke(cr);
                }
                if (st.borderLeftWidth > 0) {
                    cairo_set_line_width(cr, st.borderLeftWidth);
                    cairo_move_to(cr, st.borderLeftWidth * 0.5, 0);
                    cairo_line_to(cr, st.borderLeftWidth * 0.5, box.h);
                    cairo_stroke(cr);
                }
                if (st.borderRightWidth > 0) {
                    cairo_set_line_width(cr, st.borderRightWidth);
                    cairo_move_to(cr, box.w - st.borderRightWidth * 0.5, 0);
                    cairo_line_to(cr, box.w - st.borderRightWidth * 0.5, box.h);
                    cairo_stroke(cr);
                }
            }
        }
    }

    if (useGroup) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, st.opacity);
    }
    cairo_restore(cr);
}

void WlCairoWindow::openIme(const std::string &uuid, const std::string &initialText,
                            const std::string &placeholder, int maxLen, ImeFinishCallback cb) {
    mIme.active = true;
    mIme.uuid = uuid;
    mIme.initialText = initialText;
    mIme.text = initialText;
    mIme.placeholder = placeholder.empty() ? "输入内容..." : placeholder;
    mIme.maxLen = maxLen;
    mIme.page = 0;
    mIme.pressedAction.clear();
    mIme.cb = std::move(cb);
    mDirty = true;
}

void WlCairoWindow::closeIme(const std::string &uuid, bool invokeCancel) {
    if (!mIme.active) return;
    if (!uuid.empty() && mIme.uuid != uuid) return;
    auto cb = std::move(mIme.cb);
    std::string id = mIme.uuid;
    std::string initTxt = mIme.initialText;
    mIme.active = false;
    mIme.keys.clear();
    mDirty = true;
    if (invokeCancel && cb) {
        cb(id, initTxt, false);
    }
}

void WlCairoWindow::paintImeOverlay(cairo_t *cr) {
    if (!mIme.active) return;
    mIme.keys.clear();

    // Pure-black #000000 backdrop across entire 800x254 strip
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 1.0);
    cairo_rectangle(cr, 0, 0, mLogicalW, mLogicalH);
    cairo_fill(cr);

    cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);

    // Top bar: [取消] [ #111113 text input box + live cursor ] [确定]
    auto addKey = [&](float x, float y, float w, float h, const std::string &lbl, const std::string &act,
                      bool accent = false, bool subtle = false) {
        mIme.keys.push_back(KeyRect{x, y, w, h, lbl, act});
        bool pressed = (mIme.pressedAction == act);
        roundedRectPath(cr, x, y, w, h, 8.0);
        if (accent) {
            cairo_set_source_rgba(cr, pressed ? 0.02 : 0.04, pressed ? 0.40 : 0.52, pressed ? 0.82 : 1.0, 1.0);
        } else if (pressed) {
            cairo_set_source_rgba(cr, 0.22, 0.23, 0.26, 1.0);
        } else if (subtle) {
            cairo_set_source_rgba(cr, 0.10, 0.10, 0.12, 1.0);
        } else {
            cairo_set_source_rgba(cr, 0.067, 0.067, 0.075, 1.0); // #111113
        }
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.16, 0.16, 0.18, 1.0); // #28282E 1px crisp border
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);

        cairo_set_font_size(cr, lbl.size() > 3 ? 17.0 : 20.0);
        cairo_text_extents_t ext{};
        cairo_text_extents(cr, lbl.c_str(), &ext);
        cairo_font_extents_t fext{};
        cairo_font_extents(cr, &fext);
        cairo_set_source_rgba(cr, 0.96, 0.96, 0.98, 1.0);
        double tx = x + (w - (ext.x_advance > 0 ? ext.x_advance : ext.width)) * 0.5;
        double ty = y + (h + fext.ascent - fext.descent) * 0.5;
        cairo_move_to(cr, tx, ty);
        cairo_show_text(cr, lbl.c_str());
    };

    addKey(6, 4, 76, 40, "取消", "__CANCEL__", false, true);
    addKey(718, 4, 76, 40, "确定", "__CONFIRM__", true, false);

    // Input preview box
    roundedRectPath(cr, 88, 4, 624, 40, 8.0);
    cairo_set_source_rgba(cr, 0.05, 0.05, 0.06, 1.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.04, 0.52, 1.0, 0.85);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);

    cairo_save(cr);
    cairo_rectangle(cr, 96, 6, 608, 36);
    cairo_clip(cr);
    cairo_set_font_size(cr, 20.0);
    cairo_font_extents_t fext{};
    cairo_font_extents(cr, &fext);
    double baseY = 4 + (40 + fext.ascent - fext.descent) * 0.5;
    if (mIme.text.empty()) {
        cairo_set_source_rgba(cr, 0.45, 0.46, 0.49, 1.0);
        cairo_move_to(cr, 100, baseY);
        cairo_show_text(cr, mIme.placeholder.c_str());
        // Cursor bar at start
        cairo_set_source_rgba(cr, 0.04, 0.52, 1.0, 1.0);
        cairo_rectangle(cr, 98, 11, 2.0, 26.0);
        cairo_fill(cr);
    } else {
        cairo_text_extents_t ext{};
        cairo_text_extents(cr, mIme.text.c_str(), &ext);
        double tw = ext.x_advance > 0 ? ext.x_advance : ext.width;
        double startX = (tw > 590.0) ? (96.0 + 592.0 - tw) : 100.0;
        cairo_set_source_rgba(cr, 0.97, 0.97, 0.99, 1.0);
        cairo_move_to(cr, startX, baseY);
        cairo_show_text(cr, mIme.text.c_str());
        cairo_set_source_rgba(cr, 0.04, 0.52, 1.0, 1.0);
        cairo_rectangle(cr, startX + tw + 2.0, 11, 2.0, 26.0);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    // 4-row keyboard grid across y = 50..250 (each row 46px tall, 4px gap)
    static const char *kRow0Lower[10] = {"q","w","e","r","t","y","u","i","o","p"};
    static const char *kRow1Lower[9]  = {"a","s","d","f","g","h","j","k","l"};
    static const char *kRow2Lower[7]  = {"z","x","c","v","b","n","m"};

    static const char *kRow0Upper[10] = {"Q","W","E","R","T","Y","U","I","O","P"};
    static const char *kRow1Upper[9]  = {"A","S","D","F","G","H","J","K","L"};
    static const char *kRow2Upper[7]  = {"Z","X","C","V","B","N","M"};

    static const char *kRow0Num[10]   = {"1","2","3","4","5","6","7","8","9","0"};
    static const char *kRow1Num[10]   = {"-","/",":",";","(",")","$","&","@","\""};
    static const char *kRow2Num[8]    = {"#","%","?","!","+","=","*","~"};

    float y0 = 50.0f, kh = 46.0f, gapY = 4.0f;
    if (mIme.page == 0 || mIme.page == 1) {
        const char *const *r0 = (mIme.page == 1) ? kRow0Upper : kRow0Lower;
        const char *const *r1 = (mIme.page == 1) ? kRow1Upper : kRow1Lower;
        const char *const *r2 = (mIme.page == 1) ? kRow2Upper : kRow2Lower;

        // Row 0: 10 keys
        float kw = (788.0f - 9 * 4.0f) / 10.0f;
        for (int i = 0; i < 10; ++i) {
            addKey(6.0f + i * (kw + 4.0f), y0, kw, kh, r0[i], std::string("INS:") + r0[i]);
        }
        // Row 1: 9 keys centered
        float y1 = y0 + kh + gapY;
        float r1Start = 6.0f + (kw + 4.0f) * 0.5f;
        for (int i = 0; i < 9; ++i) {
            addKey(r1Start + i * (kw + 4.0f), y1, kw, kh, r1[i], std::string("INS:") + r1[i]);
        }
        // Row 2: Shift + 7 keys + Backspace
        float y2 = y1 + kh + gapY;
        addKey(6.0f, y2, 102.0f, kh, mIme.page == 1 ? "⇧ 大写" : "⇧ 小写", "__SHIFT__", false, true);
        float r2Start = 114.0f;
        float kw2 = (572.0f - 6 * 4.0f) / 7.0f;
        for (int i = 0; i < 7; ++i) {
            addKey(r2Start + i * (kw2 + 4.0f), y2, kw2, kh, r2[i], std::string("INS:") + r2[i]);
        }
        addKey(692.0f, y2, 102.0f, kh, "⌫ 退格", "__BACKSPACE__", false, true);
    } else {
        float kw = (788.0f - 9 * 4.0f) / 10.0f;
        for (int i = 0; i < 10; ++i) {
            addKey(6.0f + i * (kw + 4.0f), y0, kw, kh, kRow0Num[i], std::string("INS:") + kRow0Num[i]);
        }
        float y1 = y0 + kh + gapY;
        for (int i = 0; i < 10; ++i) {
            addKey(6.0f + i * (kw + 4.0f), y1, kw, kh, kRow1Num[i], std::string("INS:") + kRow1Num[i]);
        }
        float y2 = y1 + kh + gapY;
        float kw2 = (680.0f - 7 * 4.0f) / 8.0f;
        for (int i = 0; i < 8; ++i) {
            addKey(6.0f + i * (kw2 + 4.0f), y2, kw2, kh, kRow2Num[i], std::string("INS:") + kRow2Num[i]);
        }
        addKey(692.0f, y2, 102.0f, kh, "⌫ 退格", "__BACKSPACE__", false, true);
    }

    // Row 3: Mode toggle, '_', '-', '@', Space, '.', '/', Clear
    float y3 = y0 + 3 * (kh + gapY);
    addKey(6.0f,   y3, 96.0f, kh, (mIme.page == 2) ? "ABC" : "123#", "__MODE__", false, true);
    addKey(106.0f, y3, 64.0f, kh, "_", "INS:_");
    addKey(174.0f, y3, 64.0f, kh, ".", "INS:.");
    addKey(242.0f, y3, 304.0f, kh, "空格", "INS: ");
    addKey(550.0f, y3, 64.0f, kh, "/", "INS:/");
    addKey(618.0f, y3, 64.0f, kh, "@", "INS:@");
    addKey(686.0f, y3, 108.0f, kh, "清空", "__CLEAR__", false, true);
}

bool WlCairoWindow::handleImeTouch(TouchPhase phase, float lx, float ly) {
    if (phase == TouchPhase::Down) {
        mIme.pressedAction.clear();
        for (const auto &k : mIme.keys) {
            if (lx >= k.x && lx <= k.x + k.w && ly >= k.y && ly <= k.y + k.h) {
                mIme.pressedAction = k.action;
                mDirty = true;
                break;
            }
        }
        return true;
    }
    if (phase == TouchPhase::Up) {
        std::string act;
        for (const auto &k : mIme.keys) {
            if (lx >= k.x && lx <= k.x + k.w && ly >= k.y && ly <= k.y + k.h) {
                act = k.action;
                break;
            }
        }
        bool matched = (!act.empty() && act == mIme.pressedAction);
        mIme.pressedAction.clear();
        mDirty = true;
        if (!matched) return true;

        if (act == "__CANCEL__") {
            auto cb = std::move(mIme.cb);
            std::string id = mIme.uuid;
            std::string initTxt = mIme.initialText;
            mIme.active = false;
            if (cb) cb(id, initTxt, false);
        } else if (act == "__CONFIRM__") {
            auto cb = std::move(mIme.cb);
            std::string id = mIme.uuid;
            std::string finalTxt = mIme.text;
            mIme.active = false;
            if (cb) cb(id, finalTxt, true);
        } else if (act == "__SHIFT__") {
            mIme.page = (mIme.page == 1) ? 0 : 1;
        } else if (act == "__MODE__") {
            mIme.page = (mIme.page == 2) ? 0 : 2;
        } else if (act == "__BACKSPACE__") {
            popLastUtf8(mIme.text);
        } else if (act == "__CLEAR__") {
            mIme.text.clear();
        } else if (act.rfind("INS:", 0) == 0) {
            std::string ch = act.substr(4);
            if (mIme.maxLen <= 0 || static_cast<int>(mIme.text.size() + ch.size()) <= mIme.maxLen) {
                mIme.text += ch;
            }
        }
        return true;
    }
    return true;
}

void WlCairoWindow::openPowerMenu(PowerActionCallback cb) {
    mPowerMenu.active = true;
    mPowerMenu.cb = std::move(cb);
    mDirty = true;
}

void WlCairoWindow::closePowerMenu() {
    mPowerMenu.active = false;
    mPowerMenu.buttons.clear();
    mDirty = true;
}

void WlCairoWindow::paintPowerMenuOverlay(cairo_t *cr) {
    if (!mPowerMenu.active) return;
    mPowerMenu.buttons.clear();

    // Pure-black #000000 backdrop
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 1.0);
    cairo_rectangle(cr, 0, 0, mLogicalW, mLogicalH);
    cairo_fill(cr);

    cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 22.0);
    cairo_set_source_rgba(cr, 0.96, 0.96, 0.98, 1.0);
    cairo_move_to(cr, 24.0, 38.0);
    cairo_show_text(cr, "电源与系统切换");

    // Cancel pill
    mPowerMenu.buttons.push_back(KeyRect{696, 12, 84, 38, "取消", "CANCEL"});
    roundedRectPath(cr, 696, 12, 84, 38, 10.0);
    cairo_set_source_rgba(cr, 0.10, 0.10, 0.12, 1.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.22, 0.22, 0.25, 1.0);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);
    cairo_set_font_size(cr, 18.0);
    cairo_set_source_rgba(cr, 0.90, 0.90, 0.92, 1.0);
    cairo_move_to(cr, 720, 37);
    cairo_show_text(cr, "取消");

    struct CardDef {
        const char *title;
        const char *sub;
        const char *act;
        double r, g, b;
    };
    static const CardDef cards[4] = {
        {"息屏待机", "关闭背光省电", "SCREEN_OFF", 0.07, 0.07, 0.08},
        {"原厂系统", "切换回有道固件", "STOCK", 0.05, 0.16, 0.30},
        {"重启设备", "重新启动 OpenPenOS", "REBOOT", 0.07, 0.07, 0.08},
        {"关机", "安全关闭电源", "POWEROFF", 0.24, 0.06, 0.06},
    };

    float startX = 20.0f, gap = 14.0f;
    float cw = (760.0f - 3 * gap) / 4.0f;
    float cy = 66.0f, ch = 166.0f;
    for (int i = 0; i < 4; ++i) {
        float cx = startX + i * (cw + gap);
        mPowerMenu.buttons.push_back(KeyRect{cx, cy, cw, ch, cards[i].title, cards[i].act});
        roundedRectPath(cr, cx, cy, cw, ch, 14.0);
        cairo_set_source_rgba(cr, cards[i].r, cards[i].g, cards[i].b, 1.0);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.20, 0.21, 0.24, 1.0);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);

        cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 22.0);
        cairo_text_extents_t ext{};
        cairo_text_extents(cr, cards[i].title, &ext);
        cairo_set_source_rgba(cr, 0.97, 0.97, 0.99, 1.0);
        cairo_move_to(cr, cx + (cw - ext.width) * 0.5, cy + 78.0);
        cairo_show_text(cr, cards[i].title);

        cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 15.0);
        cairo_text_extents(cr, cards[i].sub, &ext);
        cairo_set_source_rgba(cr, 0.65, 0.66, 0.70, 1.0);
        cairo_move_to(cr, cx + (cw - ext.width) * 0.5, cy + 114.0);
        cairo_show_text(cr, cards[i].sub);
    }
}

bool WlCairoWindow::handlePowerMenuTouch(TouchPhase phase, float lx, float ly) {
    if (phase != TouchPhase::Up) return true;
    for (const auto &b : mPowerMenu.buttons) {
        if (lx >= b.x && lx <= b.x + b.w && ly >= b.y && ly <= b.y + b.h) {
            auto cb = mPowerMenu.cb;
            closePowerMenu();
            if (cb) {
                if (b.action == "SCREEN_OFF") cb(PowerAction::ScreenOff);
                else if (b.action == "STOCK") cb(PowerAction::SwitchStock);
                else if (b.action == "REBOOT") cb(PowerAction::Reboot);
                else if (b.action == "POWEROFF") cb(PowerAction::PowerOff);
                else cb(PowerAction::Cancel);
            }
            break;
        }
    }
    return true;
}

void WlCairoWindow::paintToastOverlay(cairo_t *cr) {
    if (mToast.text.empty()) return;
    cairo_select_font_face(cr, "WenQuanYi Micro Hei", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 19.0);
    cairo_text_extents_t ext{};
    cairo_text_extents(cr, mToast.text.c_str(), &ext);
    cairo_font_extents_t fext{};
    cairo_font_extents(cr, &fext);

    double tw = std::min<double>(mLogicalW - 48.0, (ext.x_advance > 0 ? ext.x_advance : ext.width) + 36.0);
    double th = 42.0;
    double tx = (mLogicalW - tw) * 0.5;
    double ty = mLogicalH - th - 16.0;

    roundedRectPath(cr, tx, ty, tw, th, 21.0);
    cairo_set_source_rgba(cr, 0.08, 0.08, 0.10, 0.96);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.25, 0.26, 0.30, 1.0);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);

    cairo_save(cr);
    cairo_rectangle(cr, tx + 14.0, ty, tw - 28.0, th);
    cairo_clip(cr);
    cairo_set_source_rgba(cr, 0.97, 0.97, 0.99, 1.0);
    double textX = tx + std::max(14.0, (tw - (ext.x_advance > 0 ? ext.x_advance : ext.width)) * 0.5);
    double textY = ty + (th + fext.ascent - fext.descent) * 0.5;
    cairo_move_to(cr, textX, textY);
    cairo_show_text(cr, mToast.text.c_str());
    cairo_restore(cr);
}

void WlCairoWindow::paintScene(cairo_t *cr, DomNode *root) {
    // Pure-black 0xFF000000 across the entire physical surface (including off-strip rows!)
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 1.0);
    cairo_paint(cr);
    cairo_restore(cr);

    cairo_save(cr);
    cairo_translate(cr, 0.0, mStripMode ? mOffsetY : 0.0);
    cairo_rectangle(cr, 0.0, 0.0, mLogicalW, mLogicalH);
    cairo_clip(cr);

    if (mPowerMenu.active) {
        paintPowerMenuOverlay(cr);
    } else if (mIme.active) {
        paintImeOverlay(cr);
    } else if (root) {
        computeFlexLayout(root, static_cast<float>(mLogicalW), static_cast<float>(mLogicalH), mMeasureCr);
        paintNode(cr, root);
    }
    paintToastOverlay(cr);
    cairo_restore(cr);
}

void WlCairoWindow::renderAndPresent(DomNode *root) {
    if (!mConfigured || !mSurface) return;

    int idx = mBuffers[mCurBuf].busy ? (1 - mCurBuf) : mCurBuf;
    if (mBuffers[idx].busy) {
        // Both buffers busy; keep dirty flag set for next dispatch
        return;
    }
    mCurBuf = 1 - idx;
    ShmBuffer &buf = mBuffers[idx];

    cairo_t *cr = cairo_create(buf.cairoSurface);
    paintScene(cr, root);
    cairo_destroy(cr);
    cairo_surface_flush(buf.cairoSurface);

    buf.busy = true;
    wl_surface_attach(mSurface, buf.buffer, 0, 0);
    wl_surface_damage_buffer(mSurface, 0, 0, mBufW, mBufH);
    wl_surface_commit(mSurface);
    wl_display_flush(mDisplay);
    mDirty = false;
}

bool WlCairoWindow::captureViewportPng(const std::string &outPath, DomNode *root) {
    cairo_surface_t *cap = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, mLogicalW, mLogicalH);
    cairo_t *cr = cairo_create(cap);
    bool savedStrip = mStripMode;
    mStripMode = false;
    paintScene(cr, root);
    mStripMode = savedStrip;
    cairo_destroy(cr);
    cairo_surface_flush(cap);
    cairo_status_t st = cairo_surface_write_to_png(cap, outPath.c_str());
    cairo_surface_destroy(cap);
    return st == CAIRO_STATUS_SUCCESS;
}

} // namespace openfalcon
