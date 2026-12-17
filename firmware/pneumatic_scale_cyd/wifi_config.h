#pragma once

// WiFi 凭据不写死在代码里：通过屏幕 WIFI 页手动扫描/输入，
// 保存在 NVS 命名空间 "wifi"（键 ssid / pass），开机自动连接。
// 本文件只放 OTA 身份配置。

#define OTA_HOSTNAME "pneumatic-scale"
#define OTA_PASSWORD "scale1234"
