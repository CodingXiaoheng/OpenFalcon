// SPDX-License-Identifier: MIT
import * as wifi from "wifi";
import * as volume from "volume";
import * as systemInfo from "systemInfo";
import * as globalMod from "global";

export default {
  name: "OpenPenSettings",
  data() {
    return {
      brightness: 65,
      vol: 60,
      wifiConnected: false,
      connectedSsid: "",
      wifiState: "未连接",
      wifiIp: "",
      scanning: false,
      connectingSsid: "",
      scanHint: "正在搜索附近 2.4GHz 热点...",
      networks: [],
      sn: "",
      mac: "",
      renderer: "GLES2",
      imeUuid: "",
      pollTimer: 0
    };
  },
  mounted() {
    this.reload();
    this.scanWifi(true);
  },
  beforeDestroy() {
    if (this.pollTimer) clearInterval(this.pollTimer);
  },
  methods: {
    reload() {
      try { this.brightness = globalMod.getBrightness(); } catch (_) {}
      try {
        const v = volume.getVolume();
        if (v && typeof v.volume === "number") this.vol = v.volume;
      } catch (_) {}
      try {
        const w = wifi.getStatus();
        if (w) {
          this.wifiConnected = !!w.connected;
          this.connectedSsid = w.connected ? (w.ssid || "") : "";
          if (w.connected) {
            this.wifiState = "已连接: " + (w.ssid || "");
          } else if (w.state === "ASSOCIATING" || w.state === "AUTHENTICATING" || w.state === "FOUR_WAY_HANDSHAKE" || w.state === "GROUP_HANDSHAKE") {
            this.wifiState = "正在握手: " + (w.ssid || this.connectingSsid || "");
          } else {
            this.wifiState = "未连接";
          }
          this.wifiIp = w.ip || "";
        }
      } catch (_) {}
      try {
        const s = systemInfo.getSystemInfo();
        if (s) {
          this.sn = s.sn || "";
          this.mac = s.mac || "";
          this.renderer = s.renderer || "Cairo-SHM";
        }
      } catch (_) {}
    },
    goBack() {
      if ($falcon.getCurrentPages().length > 1) {
        $falcon.finish();
      } else {
        $falcon.redirectTo("index");
      }
    },
    setBright(v) {
      globalMod.setBrightness(v);
      this.brightness = v;
    },
    setVol(v) {
      volume.setVolume(v);
      this.vol = v;
    },
    scanWifi(silent) {
      if (this.scanning) return;
      this.scanning = true;
      this.scanHint = "正在扫描附近 2.4GHz 热点...";
      if (!silent) {
        $falcon.toast("正在扫描附近 2.4GHz Wi-Fi...");
      }
      try {
        wifi.scan({
          success: (list) => {
            this.scanning = false;
            const arr = Array.isArray(list) ? list : [];
            this.networks = arr;
            this.reload();
            if (arr.length > 0) {
              this.scanHint = "已发现 " + arr.length + " 个热点（上下滑动查看更多）";
              if (!silent) {
                $falcon.toast("扫描完成，发现 " + arr.length + " 个热点");
              }
            } else {
              this.scanHint = "未发现附近 2.4GHz 热点（本机仅支持 2.4GHz 频段）";
              if (!silent) {
                $falcon.toast("未发现附近 2.4GHz 热点");
              }
            }
          },
          complete: () => {
            this.scanning = false;
          }
        });
      } catch (_) {
        this.scanning = false;
        this.scanHint = "Wi-Fi 扫描调用失败";
      }
    },
    startConnectPoll(targetSsid) {
      if (this.pollTimer) clearInterval(this.pollTimer);
      this.connectingSsid = targetSsid;
      let ticks = 0;
      this.pollTimer = setInterval(() => {
        ticks++;
        this.reload();
        if (this.wifiConnected && this.connectedSsid === targetSsid) {
          if (this.wifiIp || ticks >= 4) {
            clearInterval(this.pollTimer);
            this.pollTimer = 0;
            this.connectingSsid = "";
            $falcon.toast("已连接 " + targetSsid + (this.wifiIp ? (" · " + this.wifiIp) : ""));
          }
        } else if (ticks >= 8) {
          clearInterval(this.pollTimer);
          this.pollTimer = 0;
          this.connectingSsid = "";
          $falcon.toast("连接未完成，请检查密码或热点认证");
        }
      }, 1500);
    },
    disconnectWifi() {
      try {
        wifi.disconnect();
        this.wifiConnected = false;
        this.connectedSsid = "";
        this.wifiIp = "";
        this.wifiState = "已断开";
        $falcon.toast("已断开当前 Wi-Fi");
        setTimeout(() => this.reload(), 800);
      } catch (_) {}
    },
    connectNetwork(net) {
      if (!net || !net.ssid) return;
      const ssid = net.ssid;
      const sec = net.security || (net.secure ? "PSK" : "OPEN");

      if (sec === "OPEN") {
        wifi.connect({ ssid: ssid, password: "", security: "OPEN" });
        $falcon.toast("正在直连开放网络 " + ssid + " ...");
        this.startConnectPoll(ssid);
        return;
      }

      const onDone = (uuid, jsonStr) => {
        if (uuid !== this.imeUuid) return;
        globalMod.off("textEditFinished", onDone);
        try {
          const res = JSON.parse(jsonStr || "{}");
          if (res.editConfirmed) {
            const pwd = res.text || "";
            if (!pwd) {
              $falcon.toast("密码不能为空");
              return;
            }
            wifi.connect({ ssid: ssid, password: pwd, security: sec });
            $falcon.toast("正在连接 " + ssid + " ...");
            this.startConnectPoll(ssid);
          }
        } catch (_) {}
      };
      globalMod.on("textEditFinished", onDone);
      this.imeUuid = globalMod.startTextEdit({
        text: "",
        placeholder: sec === "EAP"
          ? ("输入 账号:密码 连接企业网 " + ssid)
          : ("输入 " + ssid + " 密码（至少 8 位）")
      });
    },
    formatNetRight(n) {
      const secTxt = n.security === "OPEN" ? "开放直连" : (n.security === "EAP" ? "企业网" : "加密");
      if (this.wifiConnected && n.ssid === this.connectedSsid) {
        return "当前已连接" + (this.wifiIp ? (" · " + this.wifiIp) : "");
      }
      if (this.connectingSsid && n.ssid === this.connectingSsid) {
        return "正在连接...";
      }
      return secTxt + " · " + n.rssi + " dBm · 点击连接";
    }
  },
  style: {
    root: {
      width: "800px",
      height: "254px",
      backgroundColor: "#000000",
      flexDirection: "column"
    },
    header: {
      width: "800px",
      height: "40px",
      backgroundColor: "#000000",
      borderBottomWidth: "1px",
      borderColor: "#1c1c21",
      flexDirection: "row",
      alignItems: "center",
      justifyContent: "space-between",
      paddingLeft: "14px",
      paddingRight: "16px"
    },
    backBtn: {
      height: "28px",
      paddingLeft: "12px",
      paddingRight: "12px",
      backgroundColor: "#101014",
      borderRadius: "8px",
      borderWidth: "1px",
      borderColor: "#28282f",
      justifyContent: "center"
    },
    backTxt: {
      fontSize: "15px",
      color: "#f5f5f7"
    },
    titleTxt: {
      fontSize: "18px",
      fontWeight: "bold",
      color: "#f5f5f7"
    },
    scroller: {
      width: "800px",
      height: "214px",
      backgroundColor: "#000000",
      paddingLeft: "18px",
      paddingRight: "18px",
      paddingTop: "8px",
      paddingBottom: "14px"
    },
    dualRow: {
      width: "764px",
      flexDirection: "row",
      justifyContent: "space-between",
      marginBottom: "8px"
    },
    halfSection: {
      width: "376px",
      backgroundColor: "#0b0b0e",
      borderWidth: "1px",
      borderColor: "#222227",
      borderRadius: "12px",
      padding: "10px",
      flexDirection: "column"
    },
    section: {
      width: "764px",
      backgroundColor: "#0b0b0e",
      borderWidth: "1px",
      borderColor: "#222227",
      borderRadius: "12px",
      padding: "11px",
      marginBottom: "10px",
      flexDirection: "column"
    },
    rowBetween: {
      flexDirection: "row",
      alignItems: "center",
      justifyContent: "space-between"
    },
    btnGroup: {
      flexDirection: "row",
      alignItems: "center"
    },
    chipRow: {
      flexDirection: "row",
      alignItems: "center",
      marginTop: "6px"
    },
    chipSm: {
      height: "30px",
      paddingLeft: "12px",
      paddingRight: "12px",
      backgroundColor: "#141419",
      borderWidth: "1px",
      borderColor: "#2c2c34",
      borderRadius: "7px",
      marginRight: "7px",
      justifyContent: "center",
      alignItems: "center"
    },
    chipSmActive: {
      height: "30px",
      paddingLeft: "12px",
      paddingRight: "12px",
      backgroundColor: "#0a84ff",
      borderRadius: "7px",
      marginRight: "7px",
      justifyContent: "center",
      alignItems: "center"
    },
    chip: {
      height: "30px",
      paddingLeft: "14px",
      paddingRight: "14px",
      backgroundColor: "#141419",
      borderWidth: "1px",
      borderColor: "#2c2c34",
      borderRadius: "8px",
      marginLeft: "8px",
      justifyContent: "center",
      alignItems: "center"
    },
    chipActive: {
      height: "30px",
      paddingLeft: "14px",
      paddingRight: "14px",
      backgroundColor: "#0a84ff",
      borderRadius: "8px",
      marginLeft: "8px",
      justifyContent: "center",
      alignItems: "center"
    },
    chipTxt: {
      fontSize: "14px",
      color: "#f2f2f7"
    },
    ssidName: {
      fontSize: "15px",
      color: "#f5f5f7"
    },
    ssidConnected: {
      fontSize: "15px",
      fontWeight: "bold",
      color: "#30d158"
    },
    label: {
      fontSize: "16px",
      fontWeight: "bold",
      color: "#f5f5f7"
    },
    sub: {
      fontSize: "13px",
      color: "#8e8e93"
    },
    hintTxt: {
      fontSize: "13px",
      color: "#8e8e93",
      marginTop: "4px"
    },
    ssidRow: {
      height: "36px",
      borderTopWidth: "1px",
      borderColor: "#1c1c22",
      marginTop: "5px",
      flexDirection: "row",
      alignItems: "center",
      justifyContent: "space-between"
    }
  },
  render(h) {
    const bLevels = [
      { label: "省电 25", val: 25 },
      { label: "标准 65", val: 65 },
      { label: "明亮 130", val: 130 },
      { label: "最高 220", val: 220 }
    ];
    const vLevels = [
      { label: "静音", val: 0 },
      { label: "40%", val: 40 },
      { label: "70%", val: 70 },
      { label: "100%", val: 100 }
    ];

    return h("div", { staticClass: ["root"] }, [
      h("div", { staticClass: ["header"] }, [
        h("div", { staticClass: ["backBtn"], on: { click: () => this.goBack() } }, [
          h("text", { staticClass: ["backTxt"] }, ["← 返回桌面"])
        ]),
        h("text", { staticClass: ["titleTxt"] }, ["系统设置"]),
        h("text", { staticClass: ["sub"] }, ["OpenFalcon PureBlack"])
      ]),
      h("scroller", { staticClass: ["scroller"] }, [
        h("div", { staticClass: ["dualRow"] }, [
          h("div", { staticClass: ["halfSection"] }, [
            h("text", { staticClass: ["label"] }, ["屏幕亮度（纯黑省电）"]),
            h("div", { staticClass: ["chipRow"] }, bLevels.map((b) =>
              h("div", {
                key: "b" + b.val,
                staticClass: [Math.abs(this.brightness - b.val) < 15 ? "chipSmActive" : "chipSm"],
                on: { click: () => this.setBright(b.val) }
              }, [h("text", { staticClass: ["chipTxt"] }, [b.label])])
            ))
          ]),
          h("div", { staticClass: ["halfSection"] }, [
            h("text", { staticClass: ["label"] }, ["扬声器音量"]),
            h("div", { staticClass: ["chipRow"] }, vLevels.map((v) =>
              h("div", {
                key: "v" + v.val,
                staticClass: [Math.abs(this.vol - v.val) < 12 ? "chipSmActive" : "chipSm"],
                on: { click: () => this.setVol(v.val) }
              }, [h("text", { staticClass: ["chipTxt"] }, [v.label])])
            ))
          ])
        ]),
        h("div", { staticClass: ["section"] }, [
          h("div", { staticClass: ["rowBetween"] }, [
            h("text", { staticClass: ["label"] }, [
              "无线网络 (" + this.wifiState + (this.wifiIp ? " · " + this.wifiIp : "") + ")"
            ]),
            h("div", { staticClass: ["btnGroup"] }, [
              ...(this.wifiConnected ? [
                h("div", { staticClass: ["chip"], on: { click: () => this.disconnectWifi() } }, [
                  h("text", { staticClass: ["chipTxt"] }, ["断开"])
                ])
              ] : []),
              h("div", {
                staticClass: [this.scanning ? "chipActive" : "chip"],
                on: { click: () => this.scanWifi(false) }
              }, [
                h("text", { staticClass: ["chipTxt"] }, [this.scanning ? "扫描中..." : "扫描热点"])
              ])
            ])
          ]),
          h("text", { staticClass: ["hintTxt"] }, [this.scanHint]),
          ...this.networks.slice(0, 24).map((n) =>
            h("div", {
              key: n.ssid,
              staticClass: ["ssidRow"],
              on: { click: () => this.connectNetwork(n) }
            }, [
              h("text", {
                staticClass: [(this.wifiConnected && n.ssid === this.connectedSsid) ? "ssidConnected" : "ssidName"]
              }, [n.ssid]),
              h("text", { staticClass: ["sub"] }, [this.formatNetRight(n)])
            ])
          )
        ]),
        h("div", { staticClass: ["section"] }, [
          h("text", { staticClass: ["label"] }, ["设备信息"]),
          h("text", { staticClass: ["sub"] }, [
            "SN: " + this.sn + "   MAC: " + this.mac + "   图形渲染: " + this.renderer
          ])
        ])
      ])
    ]);
  }
};
