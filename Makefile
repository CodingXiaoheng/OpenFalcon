# SPDX-License-Identifier: MIT
CROSS_COMPILE ?=
SYSROOT ?=

CC  := $(CROSS_COMPILE)gcc
CXX := $(CROSS_COMPILE)g++

ifeq ($(strip $(CROSS_COMPILE)),)
  BUILD_DIR ?= build/host
  MULTIARCH := x86_64-linux-gnu
  SYS_CFLAGS := $(shell pkg-config --cflags cairo wayland-client libjpeg zlib 2>/dev/null || echo "-I/usr/include/cairo")
  SYS_CXXFLAGS := $(SYS_CFLAGS)
  SYS_LDFLAGS :=
else
  BUILD_DIR ?= build/aarch64
  MULTIARCH := aarch64-linux-gnu
  ifneq ($(strip $(SYSROOT)),)
    GVER := $(shell $(CXX) -dumpfullversion)
    GCC_INC := $(shell $(CC) -print-file-name=include)
    SYS_CFLAGS := -nostdinc -isystem $(GCC_INC) \
                  -isystem $(SYSROOT)/usr/include/$(MULTIARCH) \
                  -isystem $(SYSROOT)/usr/include \
                  -isystem $(SYSROOT)/usr/include/cairo
    SYS_CXXFLAGS := -nostdinc -nostdinc++ -D_GLIBCXX_USE_CXX11_ABI=1 \
                    -isystem /usr/aarch64-linux-gnu/include/c++/$(GVER) \
                    -isystem /usr/aarch64-linux-gnu/include/c++/$(GVER)/aarch64-linux-gnu \
                    -isystem $(GCC_INC) \
                    -isystem $(SYSROOT)/usr/include/$(MULTIARCH) \
                    -isystem $(SYSROOT)/usr/include \
                    -isystem $(SYSROOT)/usr/include/cairo
    SYS_LDFLAGS := -B$(SYSROOT)/usr/lib/$(MULTIARCH) \
                   -L$(SYSROOT)/usr/lib/$(MULTIARCH) \
                   -L$(SYSROOT)/lib/$(MULTIARCH) \
                   -Wl,-rpath-link,$(SYSROOT)/usr/lib/$(MULTIARCH):$(SYSROOT)/lib/$(MULTIARCH)
  endif
endif

COMMON_INC := -Iinclude -Ithird_party/quickjs -Isrc/renderer
CFLAGS   := -O2 -fPIC -D_GNU_SOURCE -DCONFIG_VERSION=\"2025-09-13\" $(COMMON_INC) $(SYS_CFLAGS)
CXXFLAGS := -O2 -std=c++17 -fPIC -Wno-invalid-offsetof $(COMMON_INC) $(SYS_CXXFLAGS)

QJS_OBJS := \
	$(BUILD_DIR)/qjs_quickjs.o \
	$(BUILD_DIR)/qjs_libregexp.o \
	$(BUILD_DIR)/qjs_libunicode.o \
	$(BUILD_DIR)/qjs_cutils.o \
	$(BUILD_DIR)/qjs_dtoa.o

RUNTIME_OBJS := \
	$(BUILD_DIR)/xdg-shell-protocol.o \
	$(BUILD_DIR)/flexbox.o \
	$(BUILD_DIR)/wl_gles_renderer.o \
	$(BUILD_DIR)/wl_cairo_window.o \
	$(BUILD_DIR)/dom_bindings.o \
	$(BUILD_DIR)/pkg_manager.o \
	$(BUILD_DIR)/power_manager.o \
	$(BUILD_DIR)/aid_client.o \
	$(BUILD_DIR)/audio_player.o \
	$(BUILD_DIR)/system_jsapis.o \
	$(BUILD_DIR)/main.o

LIB_QUICKJS := $(BUILD_DIR)/libquickjs.so
LIB_JQUICK  := $(BUILD_DIR)/libJQuickBase.so
LIB_PROXY   := $(BUILD_DIR)/libjsapi_proxy.so
BIN_MINIAPP := $(BUILD_DIR)/miniapp
BIN_CLI     := $(BUILD_DIR)/miniapp_cli

.PHONY: all clean install

all: $(LIB_QUICKJS) $(LIB_JQUICK) $(LIB_PROXY) $(BIN_MINIAPP) $(BIN_CLI)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/qjs_%.o: third_party/quickjs/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB_QUICKJS): $(QJS_OBJS)
	$(CC) $(SYS_LDFLAGS) -shared -Wl,-soname,libquickjs.so -o $@ $^ -lm -ldl -lpthread

HDR_DEPS := $(wildcard include/openfalcon/*.h include/jquick/*.h)

$(LIB_JQUICK): src/jquick_base/jquick_base.cpp $(HDR_DEPS) $(LIB_QUICKJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SYS_LDFLAGS) -shared -Wl,-soname,libJQuickBase.so $< -o $@ -L$(BUILD_DIR) -lquickjs -lpthread -ldl

$(LIB_PROXY): src/jsapi_proxy/jsapi_proxy.cpp $(HDR_DEPS) $(LIB_JQUICK) $(LIB_QUICKJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SYS_LDFLAGS) -shared -Wl,-soname,libjsapi_proxy.so $< -o $@ -L$(BUILD_DIR) -lJQuickBase -lquickjs -ldl -lpthread

$(BUILD_DIR)/xdg-shell-protocol.o: src/renderer/xdg-shell-protocol.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/flexbox.o: src/layout/flexbox.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/wl_gles_renderer.o: src/renderer/wl_gles_renderer.cpp src/renderer/wl_gles_renderer.h $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/wl_cairo_window.o: src/renderer/wl_cairo_window.cpp src/renderer/wl_gles_renderer.h $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/dom_bindings.o: src/dom/dom_bindings.cpp src/dom/jsfm_bootstrap.h $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/pkg_manager.o: src/ipc/pkg_manager.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/power_manager.o: src/runtime/power_manager.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/aid_client.o: src/runtime/aid_client.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/audio_player.o: src/runtime/audio_player.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/system_jsapis.o: src/jsapi/system_jsapis.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/main.o: src/runtime/main.cpp $(HDR_DEPS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BIN_MINIAPP): $(RUNTIME_OBJS) $(LIB_PROXY) $(LIB_JQUICK) $(LIB_QUICKJS)
	$(CXX) $(CXXFLAGS) $(SYS_LDFLAGS) -o $@ $(RUNTIME_OBJS) \
		-L$(BUILD_DIR) -Wl,-rpath,'$$ORIGIN/../lib/$(MULTIARCH):$$ORIGIN' \
		-ljsapi_proxy -lJQuickBase -lquickjs \
		-lwayland-egl -lEGL -lGLESv2 -lwayland-client -lcairo -lasound -ljpeg -lz -ldl -lpthread -lm

$(BIN_CLI): src/cli/miniapp_cli.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SYS_LDFLAGS) -o $@ $<

install: all
	install -d $(DESTDIR)/usr/bin
	install -d $(DESTDIR)/usr/lib/$(MULTIARCH)
	install -d $(DESTDIR)/usr/share/openfalcon/apps/openpen-home
	install -m 0755 $(BIN_MINIAPP) $(DESTDIR)/usr/bin/miniapp
	install -m 0755 $(BIN_CLI) $(DESTDIR)/usr/bin/miniapp_cli
	install -m 0755 $(LIB_QUICKJS) $(DESTDIR)/usr/lib/$(MULTIARCH)/libquickjs.so
	install -m 0755 $(LIB_JQUICK) $(DESTDIR)/usr/lib/$(MULTIARCH)/libJQuickBase.so
	install -m 0755 $(LIB_PROXY) $(DESTDIR)/usr/lib/$(MULTIARCH)/libjsapi_proxy.so
	install -m 0644 third_party/vue2/vue.runtime.common.prod.js $(DESTDIR)/usr/share/openfalcon/vue.runtime.common.prod.js
	install -m 0644 apps/openpen-home/* $(DESTDIR)/usr/share/openfalcon/apps/openpen-home/

clean:
	rm -rf build/host build/aarch64
