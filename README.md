# DeepSeek IoT · v0.2

ESP32-S3 一块屏 + 两个按键，接上 WiFi 后通过 MQTT 服务器和手机互通：
板子上看到状态，手机上看到画面状态；手机能点虚拟按键，板子能收到消息。

不在同一个局域网也能用，只要两边都能上网。

## 它能做什么

- **状态页**：WiFi 连没连 + 信号强度、MQTT 在线没在线 + 运行秒数、设备 ID + 消息数
- **消息页**：显示手机发来的消息（最多 3 条，最新的在上面）
- **菜单页**：发送问候 / 清空消息 / 重启设备
- **板载 RGB 灯**：绿色=全部在线，黄色慢闪=WiFi 在线但 MQTT 没连上，红色闪=WiFi 断开
- **手机网页**：看状态、按虚拟键（和实物键完全等价）、发消息、直接跳页
- **远程升级**：手机点一下，板子自己去 GitHub 下载新固件、校验、切分区重启（不用回家插线）
- **远程日志**：串口打印的东西同步发到 MQTT，手机网页上就是个串口监视器
- **远程诊断**：版本、剩余内存、复位原因、固件占用，随时查

界面长这样（`tools/ui_preview.png`，用板上同一个字体数据算出来的像素图）：

![界面预览](tools/ui_preview.png)

## 需要准备

| 东西 | 说明 |
| --- | --- |
| 开发板 | ESP32-S3 DevKit（N16R8），Arduino IDE 里选 `ESP32S3 Dev Module` |
| 屏幕 | 0.96" OLED，SSD1306，128x64，I2C 地址 0x3C |
| 按键 | 两个轻触开关（或一块按键模块） |
| 线 | 杜邦线若干 |
| 库 | U8g2、ArduinoJson、PubSubClient（已装到 `D:\arduino_documents\libraries`） |
| 网络 | 一个能上网的 WiFi（2.4GHz）；手机能上网 |

## 接线

![接线图](wiring.png)

| ESP32-S3 | 接到 | 备注 |
| --- | --- | --- |
| 3V3 | OLED VCC | 3.3V，别接 5V |
| GND | OLED GND | 共地 |
| GPIO8 | OLED SDA | I2C 数据 |
| GPIO9 | OLED SCL | I2C 时钟 |
| GPIO1 | 按键 A 一端 | 另一端接 GND，内部上拉 |
| GPIO2 | 按键 B 一端 | 另一端接 GND，内部上拉 |
| 板载 RGB | — | GPIO48，不用接线 |

GPIO1/2 不是启动引脚，上电时按着按键也不会影响启动；它们同时也是 ADC1 通道，以后要接模拟量就换别的脚。

上电后屏幕不亮先查两件事：SDA/SCL 有没有接反，VCC 是不是接到了 3V3。

## 烧录前必须改的

WiFi 账号密码放在**单独的 `config.h`** 里，这个文件不进仓库（`.gitignore` 挡着），所以公开源码不会漏密码。

第一次用：把 `config.example.h` 复制一份改名 `config.h`，填成你家的 WiFi：

```cpp
#define WIFI_SSID    "改成你的WiFi名"
#define WIFI_PASS    "改成你的WiFi密码"
```

其它默认值不用动，想要更安全可以把 `TOPIC_PREFIX` 从 `dsx` 改成别人猜不到的字符串。

> 固件启动时如果板子里（NVS）还没有 WiFi 凭据，就把 `config.h` 里的值写进去；之后一直用 NVS 里的。
> **好处**：GitHub 上公开下载的固件不含密码，OTA 升级也不会把密码搞丢。
> **换 WiFi** 不用重新烧：网页面板里发 `{"k":"wifi","ssid":"新名字","pass":"新密码"}` 就行。

然后：开发板选 **ESP32S3 Dev Module**，端口选 **COM3**（这块板子的 CH343 串口），点上传。
如果上传报 `no upload port provided`，就是端口没选对。

> 这个固件带中文点阵字体，编译出来约 1.14MB，默认分区用掉 86%。嫌它挤就在
> 工具 → Partition Scheme 里选 `16M Flash (3MB APP)` 之类的大分区，N16R8 完全放得下。

> 第一次连不上 WiFi 时板子会自动重启重试，不用管。
> ESP32-S3 只支持 2.4GHz 频段；如果是酒店/学校那种要网页登录的 WiFi，它连不上。

## 手机端怎么用

`phone.html` 是一个纯前端页面，双击用浏览器打开就行（手机浏览器也可以，界面是适配好窄屏的）。

1. 页面顶部的 Broker 保持默认 `wss://broker.emqx.io:8084/mqtt`，点 **连接**
2. 板子上电、WiFi 连上之后，页面会自动发现设备（显示设备 ID），点一下选中
3. 下面就是虚拟按键、发消息框、跳页按钮，状态面板实时更新

如果手机打开是空白页，多半是页面拿不到网络（`unpkg.com` 的 mqtt.js 加载失败），换个网络再试。

## 通信协议

主题前缀默认 `dsx`，`<id>` 是板子算出来的 6 位设备 ID（显示在状态页上）。

| 主题 | 方向 | 内容 |
| --- | --- | --- |
| `dsx/<id>/cmd` | 手机 → 板子 | `{"k":"a"}` / `{"k":"msg","t":"你好"}` / `{"k":"page","n":1}` |
| `dsx/<id>/state` | 板子 → 手机 | `{"online":true,"page":0,"msgs":2,"rssi":-58,"ip":"...","v":"0.3.0","rst":"上电","heap":...,"app":...,"part":...}`，保留消息 |
| `dsx/<id>/notify` | 板子 → 手机 | `{"t":"你好，我是设备"}` |
| `dsx/<id>/log` | 板子 → 手机 | 纯文本，串口日志的镜像 |

命令（`cmd` 主题）一览：

| 命令 | 作用 |
| --- | --- |
| `{"k":"a"}` / `{"k":"ad"}` / `{"k":"al"}` / `{"k":"b"}` / `{"k":"bd"}` / `{"k":"bl"}` | 分别等价于 A 单击 / A 双击 / A 长按 / B 单击 / B 双击 / B 长按 |
| `{"k":"page","n":0}` | 跳到第 n 页（0 状态 / 1 消息 / 2 菜单） |
| `{"k":"msg","t":"你好"}` | 消息推到 OLED |
| `{"k":"diag"}` | 让板子重新上报一遍状态（版本、内存、复位原因…） |
| `{"k":"ota","url":"https://.../iot1.ino.bin","md5":"可选"}` | 远程升级 |

`cmd` 支持的 `k`：`a` `ad` `al` `b` `bd` `bl`（对应按键 A 单击/双击/长按、B 单击/双击/长按）、`page`（带 `n` 跳页）、`msg`（带 `t` 发消息）。

板子掉线时 MQTT 的遗嘱会把 `state` 置成 `{"online":false}`，手机页面能看出来设备离线。

## 按键操作

| 操作 | 状态页/消息页 | 菜单页 |
| --- | --- | --- |
| A 单击 | 下一页 | 下一项 |
| B 单击 | 上一页 | 上一项 |
| A 双击 | 跳到菜单 | 执行选中项 |
| B 双击 | 清空消息 | 清空消息 |
| A 长按 | 回状态页 | 回状态页 |
| B 长按 | 重启设备 | 重启设备 |

## 远程升级（OTA）

**第一步：换分区表（只做一次，必须用 USB 线）**

Arduino IDE → 工具 → Partition Scheme → 选 **Minimal SPIFFS (1.9MB APP with OTA / 128KB SPIFFS)**，然后正常上传一次。
分区表没换就升级的话，设备会把新固件写坏、起来就崩。换完之后就不用再插线了。

**第二步：发版（一条命令）**

在 `D:\arduino_documents` 下双击或在终端里跑：

```bat
publish.cmd 0.3.1
```

它做四件事：用 `config.example.h`（空 WiFi 密码）编译 → 把固件复制到 `iot1\firmware\iot1.ino.bin` → 提交 → 推送到 GitHub。

> 为什么要“干净版”：仓库是公开的，固件里不能有你的 WiFi 密码。板子上真正在用的密码存在 NVS 里，
> 升级不会覆盖它，所以**开着 WiFi 也能正常 OTA**。

固件地址固定是这一条，不需要每次去复制：

```text
https://raw.githubusercontent.com/Er1SSSSS/esp32-iot/main/firmware/iot1.ino.bin
```

> 私有仓库的 raw 链接要登录才能下，设备下不了 → 仓库必须是 Public。
> 也可以用 Releases 附件链接，同样得是公开可访问的直链。

**第三步：手机上点升级**

打开 `phone.html` → “远程升级” → 链接已经预填好了（换过仓库名才需要改）→ 点“开始升级”。
屏幕会显示进度条，跑完自动重启，网页上的“固件”会变成新版本号。

升级期间板子会离线半分钟，`notify` 会报进度和失败原因。

**回滚**：新固件只有连上 MQTT 之后才会被标记为“可用”（`esp_ota_mark_app_valid_cancel_rollback`）。
如果新固件起不来、连不上网，bootloader 会自己滚回上一版（要求 bootloader 开了 rollback，Arduino 默认配置即可）。

## 远程看日志

串口里能看到的东西，MQTT 上都有：`dsx/<id>/log`。手机网页最下面那个“设备日志”卡片就是串口监视器。

写法是在固件里用 `logLine("...")` 代替 `Serial.printf(...)`，它两边都会输出。
（注意：MQTT 回调里不能直接 publish，所以回调里攒下来的提示会先存 `g_deferNotify`，下一轮 loop 再发。）

**排障流程**：设备连不上 → 网页上“上次复位”显示 `程序崩溃` / `任务看门狗` / `电压不足`，能直接定位是代码崩了、死循环了，还是供电不够。

## 排障

| 现象 | 原因 / 处理 |
| --- | --- |
| 编译报 `U8g2lib.h: No such file or directory` | 库没装在 IDE 扫描的目录：`D:\arduino_documents\libraries` |
| 上传报 `no upload port provided` | 工具 → 端口 选 COM3 |
| 屏幕黑屏但串口正常 | SDA/SCL 接反，或 OLED 地址不是 0x3C |
| 屏幕上一堆乱码 | 中文用了 `drawStr()` 而不是 `drawUTF8()` |
| 屏幕显示“WiFi 断开” | 账号密码错，或用的 5GHz 频段，或网页认证类 WiFi |
| 显示“MQTT 离线” | 网络封了 1883 端口；换手机热点试试，或换 broker |
| 手机页面发现不了设备 | 板子 WiFi 没连上；或者两边 `TOPIC_PREFIX` 不一致 |
| 升级一直 0%，几秒后报失败 | 链接不是 `.bin` 直链，或者仓库私有需要登录 |
| 升级后不断重启 / 屏幕黑 | 分区表还是老的：工具 → Partition Scheme → Minimal SPIFFS，用 USB 重烧一次 |
| 升级报 MD5 不对 | 填的 MD5 和文件对不上；别填 MD5 再试一次 |

## 文件清单

| 文件 | 作用 |
| --- | --- |
| `iot1.ino` | 固件：WiFi + MQTT + OLED 三个页面 + 按键状态机 |
| `phone.html` | 手机网页控制台，纯前端，直接用浏览器打开 |
| `wiring.png` | 接线图 |
| `tools/wiring.py` | 画接线图的脚本，改了引脚想重画图时用 |
| `tools/oled_sim.py` | u8g2 字体解码器（从库里的字体数据还原像素），模拟屏幕用 |
| `tools/preview_ui.py` | 按固件的绘制代码画出各个页面，存成 `ui_preview.png` |
| `..\build.cmd` | 工作区根目录：增量编译（固定构建目录，比 IDE 快） |
| `..\flash.cmd` | 工作区根目录：编译 + 上传（默认 COM3，可传参换口） |
| `..\.build\iot1\iot1.ino.bin` | 编译出来的固件，发布到 GitHub Release 的就是它 |

## 改界面不用烧板子

`tools/preview_ui.py` 直接读 U8g2 库里的字体数据，按固件里同样的坐标和字号把
128x64 画面画出来。改完 `iot1.ino` 的绘制代码，照着同步改一下这个脚本，就能先在电脑上看效果：

```powershell
python tools\preview_ui.py
```

几个坑记在这（都踩过）：

- 中文必须用 `drawUTF8()`，用 `drawStr()` 是按字节查字形，屏幕上全是乱码
- 字体基线是 `drawUTF8` 的 y，11px 的中文字占 y-10 到 y，行距 13 刚好不打架
- 反白标题/菜单高亮：先 `drawBox` 铺白，再 `setDrawColor(0)` 用透明模式写字

## 还没做的

- 传感器（GPIO1/2 现在给了按键，再要模拟量得换到别的 ADC1 通道，ADC2 和 WiFi 冲突）
- 断线重连后补发状态（现在是重连成功后立刻再发一次）
- 消息页不支持滚动翻历史，只显示最近 3 条
- mDNS 没做；手机端不保存历史设备列表
- OTA 没做断点续传和大文件（1.9MB 够用，再大就得换分区）
