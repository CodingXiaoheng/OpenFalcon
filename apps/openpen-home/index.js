// SPDX-License-Identifier: MIT
import * as pm from "pm";
import * as batteryInfo from "batteryInfo";
import * as wifi from "wifi";
import * as globalMod from "global";

function pad2(n) {
  return n < 10 ? "0" + n : String(n);
}

function nowClock() {
  const d = new Date();
  return pad2(d.getHours()) + ":" + pad2(d.getMinutes());
}

export default {
  name: "OpenPenHome",
  data() {
    return {
      clock: nowClock(),
      batteryPct: 100,
      charging: false,
      wifiText: "Wi-Fi",
      apps: [],
      tickTimer: 0
    };
  },
  mounted() {
    this.refreshStatus();
    this.refreshApps();
    this.tickTimer = setInterval(() => {
      this.clock = nowClock();
      this.refreshStatus();
    }, 10000);
  },
  beforeDestroy() {
    if (this.tickTimer) clearInterval(this.tickTimer);
  },
  methods: {
    onShow() {
      this.clock = nowClock();
      this.refreshStatus();
      this.refreshApps();
    },
    refreshStatus() {
      try {
        const b = batteryInfo.getBatteryInfo();
        if (b && typeof b.level === "number") {
          this.batteryPct = b.level;
          this.charging = !!b.charging;
        }
      } catch (_) {}
      try {
        const w = wifi.getStatus();
        if (w && w.connected && w.ssid) {
          this.wifiText = w.ssid;
        } else {
          this.wifiText = "未连接";
        }
      } catch (_) {}
    },
    refreshApps() {
      try {
        const list = pm.getInstalledPackages() || [];
        this.apps = Array.isArray(list) ? list : [];
      } catch (_) {
        this.apps = [];
      }
    },
    launchApp(app) {
      if (!app || !app.appid) return;
      pm.startApp(app.appid, "index");
    },
    openSettings() {
      $falcon.navTo("settings");
    },
    openPower() {
      globalMod.openPowerMenu();
    }
  },
  style: {
    root: {
      width: "800px",
      height: "254px",
      backgroundColor: "#000000",
      flexDirection: "column"
    },
    topbar: {
      width: "800px",
      height: "40px",
      backgroundColor: "#000000",
      borderBottomWidth: "1px",
      borderColor: "#18181c",
      flexDirection: "row",
      alignItems: "center",
      justifyContent: "space-between",
      paddingLeft: "18px",
      paddingRight: "14px"
    },
    brandRow: {
      flexDirection: "row",
      alignItems: "center"
    },
    brandTitle: {
      fontSize: "19px",
      fontWeight: "bold",
      color: "#f5f5f7",
      marginRight: "14px"
    },
    clockText: {
      fontSize: "18px",
      color: "#98989f"
    },
    statusRow: {
      flexDirection: "row",
      alignItems: "center"
    },
    pill: {
      height: "28px",
      paddingLeft: "10px",
      paddingRight: "10px",
      backgroundColor: "#0d0d10",
      borderWidth: "1px",
      borderColor: "#242429",
      borderRadius: "14px",
      justifyContent: "center",
      alignItems: "center",
      marginLeft: "8px"
    },
    pillText: {
      fontSize: "14px",
      color: "#d1d1d6"
    },
    pillBattCharging: {
      fontSize: "14px",
      color: "#30d158"
    },
    bodyScroller: {
      width: "800px",
      height: "214px",
      backgroundColor: "#000000",
      paddingTop: "14px",
      paddingBottom: "14px",
      paddingLeft: "18px",
      paddingRight: "18px"
    },
    gridWrap: {
      width: "764px",
      flexDirection: "row",
      flexWrap: "wrap",
      alignItems: "flex-start"
    },
    card: {
      width: "180px",
      height: "182px",
      backgroundColor: "#0b0b0e",
      borderWidth: "1px",
      borderColor: "#222227",
      borderRadius: "16px",
      marginRight: "10px",
      marginBottom: "12px",
      paddingTop: "18px",
      paddingBottom: "14px",
      paddingLeft: "12px",
      paddingRight: "12px",
      flexDirection: "column",
      alignItems: "center",
      justifyContent: "space-between"
    },
    iconWrap: {
      width: "68px",
      height: "68px",
      backgroundColor: "#141418",
      borderRadius: "16px",
      borderWidth: "1px",
      borderColor: "#26262c",
      alignItems: "center",
      justifyContent: "center"
    },
    iconImg: {
      width: "56px",
      height: "56px",
      borderRadius: "12px"
    },
    iconGlyph: {
      fontSize: "26px",
      fontWeight: "bold",
      color: "#0a84ff"
    },
    appTitle: {
      fontSize: "20px",
      fontWeight: "bold",
      color: "#f5f5f7",
      textAlign: "center",
      maxLines: "1"
    },
    appSub: {
      fontSize: "13px",
      color: "#7c7c84",
      textAlign: "center",
      maxLines: "1"
    }
  },
  render(h) {
    const cards = this.apps.map((app) =>
      h("div", {
        key: app.appid,
        staticClass: ["card"],
        on: { click: () => this.launchApp(app) }
      }, [
        h("div", { staticClass: ["iconWrap"] }, [
          app.icon
            ? h("image", { staticClass: ["iconImg"], attrs: { src: app.icon, resize: "contain" } })
            : h("text", { staticClass: ["iconGlyph"] }, [(app.appName || "A").slice(0, 1)])
        ]),
        h("text", { staticClass: ["appTitle"] }, [app.appName || app.appid]),
        h("text", { staticClass: ["appSub"] }, ["v" + (app.version || "1.0")])
      ])
    );

    // Built-in pure-black System Settings card
    cards.push(
      h("div", {
        key: "__sys_settings__",
        staticClass: ["card"],
        on: { click: () => this.openSettings() }
      }, [
        h("div", { staticClass: ["iconWrap"] }, [
          h("text", { staticClass: ["iconGlyph"] }, ["≡"])
        ]),
        h("text", { staticClass: ["appTitle"] }, ["系统设置"]),
        h("text", { staticClass: ["appSub"] }, ["网络 · 亮度 · 设备"])
      ])
    );

    return h("div", { staticClass: ["root"] }, [
      h("div", { staticClass: ["topbar"] }, [
        h("div", { staticClass: ["brandRow"] }, [
          h("text", { staticClass: ["brandTitle"] }, ["OpenPenOS"]),
          h("text", { staticClass: ["clockText"] }, [this.clock])
        ]),
        h("div", { staticClass: ["statusRow"] }, [
          h("div", { staticClass: ["pill"], on: { click: () => this.openSettings() } }, [
            h("text", { staticClass: ["pillText"] }, ["Wi-Fi: " + this.wifiText])
          ]),
          h("div", { staticClass: ["pill"] }, [
            h("text", { staticClass: [this.charging ? "pillBattCharging" : "pillText"] }, [
              (this.charging ? "⚡ " : "") + this.batteryPct + "%"
            ])
          ]),
          h("div", { staticClass: ["pill"], on: { click: () => this.openPower() } }, [
            h("text", { staticClass: ["pillText"] }, ["电源"])
          ])
        ])
      ]),
      h("scroller", { staticClass: ["bodyScroller"] }, [
        h("div", { staticClass: ["gridWrap"] }, cards)
      ])
    ]);
  }
};
