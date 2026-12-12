#pragma once
/* =============================================================================
 *  配置模板 —— 复制一份改名 config.h 再填。
 * -----------------------------------------------------------------------------
 *  为什么单独拆出来：GitHub 上的源码和固件是公开的，WiFi 密码不能进仓库。
 *  板子第一次烧录时会把 config.h 里的值写进 NVS，之后一直用 NVS 里的，
 *  OTA 更新固件不会覆盖它。
 * ==========================================================================*/

#define WIFI_SSID    "your-wifi"        // 2.4G 的 WiFi 名，ESP32 连不上 5G
#define WIFI_PASS    "your-password"

#define MQTT_HOST    "broker.emqx.io"
#define MQTT_PORT    1883
#define TOPIC_PREFIX "dsx"

#define OTA_TOKEN    ""
