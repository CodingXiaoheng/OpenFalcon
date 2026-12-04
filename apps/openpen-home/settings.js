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
      wifiState: "未连接",
      wifiIp: "",
      networks: [],
      sn: "",
      mac: "",
      imeUuid: ""
    };
  },
  mounted() {
    this.reload();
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
          this.wifiState = w.connected ? ("已连接: " + w.ssid) : w.state;
          this.wifiIp = w.ip || "";
        }
      } catch (_) {}
      try {
        const s = systemInfo.getSystemInfo();
        if (s) {
          this.sn = s.sn || "";
          this.mac = s.mac || "";
        }
      } catch (_) {}
    },
    goBack() {
      $falcon.finish();
    },
    setBright(v) {
      globalMod.setBrightness(v);
      this.brightness = v;
    },
    setVol(v) {
      volume.setVolume(v);
      this.vol = v;
    },
    scanWifi() {
      $falcon.toast("正在扫描 Wi-Fi...");
      setTimeout(() => {
        try {
          this.networks = wifi.scan() || [];
          this.reload();
        } catch (_) {}
      }, 60);
    },
    connectSsid(ssid) {
      if (!ssid) return;
      const onDone = (uuid, jsonStr) => {
        if (uuid !== this.imeUuid) return;
        globalMod.off("textEditFinished", onDone);
        try {
          const res = JSON.parse(jsonStr || "{}");
          if (res.editConfirmed) {
            wifi.connect(ssid, res.text || "");
            $falcon.toast("正在连接 " + ssid + " ...");
            setTimeout(() => this.reload(), 2500);
          }
        } catch (_) {}
      };
      globalMod.on("textEditFinished", onDone);
      this.imeUuid = globalMod.startTextEdit({
        text: "",
        placeholder: "输入 " + ssid + " 密码（开放网络可留空）"
      });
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
      height: "42px",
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
      height: "30px",
      paddingLeft: "12px",
      paddingRight: "12px",
      backgroundColor: "#101014",
      borderRadius: "8px",
      borderWidth: "1px",
      borderColor: "#28282f",
      justifyContent: "center"
    },
    backTxt: {
      fontSize: "16px",
      color: "#f5f5f7"
    },
    titleTxt: {
      fontSize: "19px",
      fontWeight: "bold",
      color: "#f5f5f7"
    },
    scroller: {
      width: "800px",
      height: "212px",
      backgroundColor: "#000000",
      paddingLeft: "18px",
      paddingRight: "18px",
      paddingTop: "10px",
      paddingBottom: "14px"
    },
    section: {
      width: "764px",
      backgroundColor: "#0b0b0e",
      borderWidth: "1px",
      borderColor: "#222227",
      borderRadius: "12px",
      padding: "12px",
      marginBottom: "10px",
      flexDirection: "column"
    },
    rowBetween: {
      flexDirection: "row",
      alignItems: "center",
      justifyContent: "space-between"
    },
    chipRow: {
      flexDirection: "row",
      alignItems: "center",
      marginTop: "8px"
    },
    chip: {
      height: "34px",
      paddingLeft: "16px",
      paddingRight: "16px",
      backgroundColor: "#141419",
      borderWidth: "1px",
      borderColor: "#2c2c34",
      borderRadius: "8px",
      marginRight: "10px",
      justifyContent: "center",
      alignItems: "center"
    },
    chipActive: {
      height: "34px",
      paddingLeft: "16px",
      paddingRight: "16px",
      backgroundColor: "#0a84ff",
      borderRadius: "8px",
      marginRight: "10px",
      justifyContent: "center",
      alignItems: "center"
    },
    chipTxt: {
      fontSize: "15px",
      color: "#f2f2f7"
    },
    label: {
      fontSize: "17px",
      fontWeight: "bold",
      color: "#f5f5f7"
    },
    sub: {
      fontSize: "14px",
      color: "#8e8e93"
    },
    ssidRow: {
      height: "38px",
      borderTopWidth: "1px",
      borderColor: "#1c1c22",
      marginTop: "6px",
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
        h("div", { staticClass: ["section"] }, [
          h("text", { staticClass: ["label"] }, ["屏幕亮度（纯黑省电模式）"]),
          h("div", { staticClass: ["chipRow"] }, bLevels.map((b) =>
            h("div", {
              key: "b" + b.val,
              staticClass: [Math.abs(this.brightness - b.val) < 15 ? "chipActive" : "chip"],
              on: { click: () => this.setBright(b.val) }
            }, [h("text", { staticClass: ["chipTxt"] }, [b.label])])
          ))
        ]),
        h("div", { staticClass: ["section"] }, [
          h("text", { staticClass: ["label"] }, ["扬声器音量"]),
          h("div", { staticClass: ["chipRow"] }, vLevels.map((v) =>
            h("div", {
              key: "v" + v.val,
              staticClass: [Math.abs(this.vol - v.val) < 12 ? "chipActive" : "chip"],
              on: { click: () => this.setVol(v.val) }
            }, [h("text", { staticClass: ["chipTxt"] }, [v.label])])
          ))
        ]),
        h("div", { staticClass: ["section"] }, [
          h("div", { staticClass: ["rowBetween"] }, [
            h("text", { staticClass: ["label"] }, ["无线网络 (" + this.wifiState + (this.wifiIp ? " · " + this.wifiIp : "") + ")"]),
            h("div", { staticClass: ["chip"], on: { click: () => this.scanWifi() } }, [
              h("text", { staticClass: ["chipTxt"] }, ["扫描热点"])
            ])
          ]),
          ...this.networks.slice(0, 8).map((n) =>
            h("div", {
              key: n.bssid || n.ssid,
              staticClass: ["ssidRow"],
              on: { click: () => this.connectSsid(n.ssid) }
            }, [
              h("text", { staticClass: ["chipTxt"] }, [n.ssid]),
              h("text", { staticClass: ["sub"] }, [n.rssi + " dBm · 点击连接"])
            ])
          )
        ]),
        h("div", { staticClass: ["section"] }, [
          h("text", { staticClass: ["label"] }, ["设备信息"]),
          h("text", { staticClass: ["sub"] }, [
            "SN: " + this.sn + "   MAC: " + this.mac + "   运行时: OpenFalcon (QuickJS 2025-09-13 + Vue 2)"
          ])
        ])
      ])
    ]);
  }
};
