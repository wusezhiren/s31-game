# S31 Game Platform

游戏目录支持中文拼音首字母、英文词首缩写及原名子串搜索，不区分大小写，例如 `HDL` / `hdl`、`CZJB` / `ZZJB`、`SMB3`。点击顶部搜索框或按手柄 `Select` / `X` / `Y` 打开软键盘，方向键选字、`A` 输入、`B` 退格、`Start` / `Select` 完成；列表态按 `B` 清空搜索，空查询时按 `B` 刷新目录。

S31 的统一游戏适配层，目标硬件为双核 320 MHz、16 MB Flash、16 MB PSRAM、800x480 RGB 屏。当前已接入 NES、GB/GBC、SMS、Game Gear、SG-1000、PCE HuCard、GBA（裁剪版 mGBA）、早期街机（Z80/8048 经典 6 款）、CPS1（36 套基板及 QSound HLE）、Mega Drive / Genesis（Gwenesis）、WonderSwan / Color（Oswan）、Neo Geo Pocket / Color（RACE）、Atari 7800（ProSystem）、Atari Lynx（Handy）、SFC/SNES（Snes9x）、Atari 2600（Stella 2014）、Vectrex（VecX）及 Game & Watch（LCD-Game-Emulator）核心。

## 档位

| 档位 | 平台 | 目标 |
| --- | --- | --- |
| 轻松满速 | FC/NES、GB/GBC、SMS/GG、SG-1000、PCE HuCard、Atari 8-bit、NGP/NGPC、WonderSwan、ColecoVision、Vectrex、Game & Watch | 60 FPS 优先，ROM 复制到 PSRAM |
| 有难度 | GBA、SFC/SNES、Mega Drive、早期街机、CPS1、Atari Lynx、Virtual Boy | 核心优化、帧率监测、白名单；不承诺全库满速 |
| 不可行 | CPS2/CPS3、Neo Geo MVS、PS1、N64、Saturn、DC、3DO、32X、NDS/3DS、全量 CD 平台 | 明确拒绝加载，避免运行时 OOM 或伪支持 |

## 落地顺序

FC -> GB/GBC -> SMS/GG/SG-1000 -> PCE -> 早期街机 -> GBA -> Mega Drive -> CPS1 -> SFC 白名单。

`include/s31/config.h` 集中维护平台上限和目标帧率。`rom_loader` 在进入核心前执行大小检查，CPS2 等不支持平台的 ROM 上限为零。视频、音频、输入接口保持核心无关，后续可分别绑定 RGB 屏 DMA、I2S/DAC 和 GPIO/矩阵扫描驱动。

手柄输入支持 Bluetooth HID 和 USB HID 两条后端。Bluetooth Classic HID 会自动扫描并连接标准游戏手柄，适用于支持蓝牙 HID 模式的 Xbox/北通等型号；Type-A 使用官方 USB HID Host，并启用 `CONFIG_USB_HOST_HUBS_SUPPORTED`，允许一个 USB Hub 下枚举多个手柄。Xbox 专用 2.4 GHz Wireless 接收器不是蓝牙 HID，需要后续专用 USB 协议驱动。外接 Hub 建议使用带独立供电型号，避免多个手柄超过板载 USB Host 约 500 mA 供电能力。

NES 显示保持原生 256x240，通过 RGB565 最近邻 2x 放大到 512x480。GB/GBC 和 Game Gear 的 160x144 画面放大到 480x432；SMS/SG-1000 的 256 像素宽画面使用 2x 整数缩放。所有画面居中显示，不拉伸、不插值。

## 游戏文件

`/mnt/publicfile/xbwyxj321to1` 是 NES 合集，包含约 326 个 `.nes` 文件，总量约 100MiB。将其 `rom/` 目录内容复制到 SD 卡的 `/roms/` 后，固件会递归扫描并统计标准 iNES ROM；当前已接入的 mapper 为 `0/1/2/3/7/94/117/180`，扫描日志会显示可识别数量。不要把整个 Windows 模拟器目录直接复制到 `/roms/`。

`/mnt/publicfile/WinKawaks街机游戏合集` 是约 4.7GiB 的 Windows Kawaks/CPS/MVS 资源，包含 `WinKawaks.exe`、INI、EEPROM 和街机 ROM。**Batch 6（CPS1）已直接支持标准 MAME 兼容 `CPS1` `.zip` 套装**（不支持 Kawaks EXE/CPS2/MVS/NeoGeo/PGM）；仍不可将该 Windows 目录整个复制到 `/roms/`，应仅筛选受支持的标准 CPS1 `.zip` 放入 `/sdcard/roms/`。

不同平台的文件可以混合放置，例如 `mario.nes`、`pokemon.gbc`、`sonic.sms`、`columns.gg`、`monaco.sg1000`、`soundtest.pce`、`arcade/pacman.zip` 和 `arcade/ffight.zip` 可以共存。游戏目录层通过扩展名、NES header 及街机 ZIP 中央目录精确探测生成统一条目；屏幕类型显示使用 `FC`、`GB`、`GBC`、`SMS`、`GG`、`SG`、`PCE`、`GBA`、`ARCADE`、`CPS1`、`MD`、`WS`、`WSC`、`NGP`、`NGPC`、`A78`、`LYNX`、`SFC`、`A26`、`VEC`、`GW`。当前可启动 NES、GB/GBC、SMS/GG/SG-1000、PCE HuCard、GBA、早期街机白名单 `.zip`、CPS1 标准 `.zip`、Mega Drive、WS/WSC、NGP/NGPC、Atari 7800、Atari Lynx、SFC/SNES、Atari 2600、Vectrex 和 Game & Watch，其他条目（含未支持 `.zip` 如 CPS2/NeoGeo/IGS PGM）显示为 `skip`。

USB 手柄支持运行时热插拔和 Hub 下连接/断开，不要求上电前插入。统一控制组合为 `Start + Select` 暂停/继续，暂停时自动保存 SRAM；`L + R + Start` 保存并返回游戏目录。存档位于 `/sdcard/saves/`。这是游戏电池存档，不是完整即时状态快照。

SMS/GG/SG-1000 使用 GPL-2.0 的 SMS Plus 核心，源码许可证位于 `third_party/smsplus/COPYING`。工程不包含 ColecoVision BIOS，也不启用 ColecoVision；不要向仓库加入受版权保护的 BIOS。

Mega Drive / Genesis 使用 Gwenesis 核心（GPLv3，见 `third_party/gwenesis/LICENSE`），支持 `.md`、`.gen`、`.smd`，以及头部探测匹配的 `.bin`，文件大小为 512 字节至 6 MiB。输出 RGB565（含 Shadow/Highlight）及 48 kHz 双声道音频；三键手柄映射为 X/Y/L → A、A → B、B/R → C、Start → Start。支持 `$200000-$20FFFF` 的 64 KiB 电池 SRAM 和 `$A130F1` 开关，带 SRAM 头或实际发生存档写入时才生成 `.sav`；不支持 Mega-CD、32X、SVP 或即时状态快照，实际硬件帧率仍需测试。

PCE 使用上游随附 GPLv2 `COPYING` 和 `CREDITS` 的 PCE-GO 核心，仅支持普通 HuCard `.pce`。当前不支持 PC Engine CD、Super CD、Arcade Card 或 BIOS 镜像；普通 HuCard 没有通用 SRAM，只有核心识别到 Populous 板载 32KiB RAM 时才启用存档。

Atari Lynx 使用 Handy（许可保留在 `third_party/handy/license.txt`），支持 `.lnx` / `.lyx`（64 B 至 4 MiB），以 HLE 引导替代外部 BIOS。原生小端 RGB565 支持横屏 160×102（4 倍为 640×408）及左右竖屏 102×160（3 倍为 306×480），同步旋转方向键；EEPROM 通过统一 `.sav` 流程持久化。

SFC/SNES 使用传统 SPC700 APU 的 Snes9x C 核心，支持 `.sfc` / `.smc`（32 KiB 至 6 MiB）及 512 B SMC 文件头；输出 256×224..239，512 宽与隔行画面抽样整理后以 2 倍显示（512×448..478）。模拟节拍按 NTSC/PAL 自动切换为 60/50 Hz，输出 48 kHz 立体声并支持电池 SRAM。ROM 按实际大小分配，大型全局状态位于 PSRAM BSS，五张指令表保持只读，RISC-V 不开启未对齐字访问优化；退出释放音频和图形状态。两款新核心均复用现有显示缓冲，板级新增常驻显存为 0 字节；任务栈分别为 16/20 KiB PSRAM。Snes9x 的上游许可含非商业限制，完整声明见 `third_party/snes9x/LICENSE`，不可将核心笼统视为纯 GPL。

Atari 2600 使用 Stella 2014（GPLv2，见 `third_party/stella2014/license.txt`），支持 `.a26`（2 KiB 至 512 KiB，拒绝流式 MovieCart），输出水平 2× 扩展后的 320×240 RGB565 与 48 kHz 立体声（含直流阻断滤波），按 NTSC/PAL 自动切换节拍；大型 TIA 查表位于 `.ext_ram.bss`。Vectrex 使用 VecX（GPLv3，见 `third_party/vecx/LICENSE.md`），支持 `.vec`（1 B 至 64 KiB），内置 BIOS 并按需分配矢量与卡带缓冲，输出 198×240 RGB565 与 48 kHz 音频（50 Hz）。Game & Watch 使用 LCD-Game-Emulator（GPLv3，见 `third_party/gw/LICENSE`），支持 `.gw`（108 B 至 400,000 B，SM500/SM5A/SM510/SM511/SM512，支持未压缩及 LZ4 格式），输出 320×240 RGB565 与 48 kHz 音频（64 Hz 刷新）。三款核心均复用现有板级显示缩放路径，无新增常驻显存。

GBA 使用裁剪版 mGBA 0.10.5（MPL-2.0，见 `third_party/mgba/LICENSE`），内置 HLE BIOS（无需外部 `gba_bios.bin`），支持 `.gba`（192 B 至 32 MiB）；`<= 4 MiB` ROM 常驻内存、`> 4 MiB` ROM 经 16 KiB 页缓存按需换页执行，32 KiB IWRAM 优先分配在内部 DIRAM，输出 240×160 RGB565（板级 PPA 3× 缩放为 720×480）与 48 kHz 立体声，支持 `.sav` 存档持久化。

早期街机（Early Arcade）结合符号隔离的 `superzazu/z80`（MIT，见 `third_party/arcade/LICENSE.z80`）及基于 `galagino` 改编的可重入 I8048 与 6 套硬件驱动（GPLv3，见 `third_party/arcade/LICENSE.galagino`），通过目录 ZIP 中央目录精确探测支持 `pacman`（及 `puckman`）、`galaga`（含 `galagamw`/`galagao`）、`dkong`（含 `dkongo`）、`frogger`（含 `froggers1`）、`digdug`（含 `digdug1`）与 `1942`（含 `1942a`/`1942b`）标准 `.zip` 套装；运行期使用纯 C11 解压与图块/色表预转换，输出本机 RGB565 `224×288`（经硬件 PPA Q4 分数缩放至 ~`364×468` 居中铺满屏幕高度）与 48 kHz 立体声（含程序化离散逻辑音效）。街机模式下采用 `Select` = 投币、`Start` = 1P 开始、`A` = 射击/动作1、`B` = 动作2、`L+R+Select` = 暂停、`L+R+Start` = 返回目录。

CPS1（Capcom Play System 1）基于 `PicoPlus-devel/pico-cps1`（GPLv3 / BSD-3-Clause / Musashi MIT，见 `third_party/cps1/LICENSE`）接入完整 36 套 CPS1 经典基板（支持 `sf2`/`sf2ce`/`sf2hf`、`ffight`、`dino`、`captcomm`、`knights`、`kod`、`wof`、`punisher`、`ghouls`、`1941`、`varth`、`cawing`、`mercs`、`strider`、`pang3`、`megaman` 等 merged / non-merged / split `.zip` 及 `qsound.zip` 补齐；缺少 DSP ROM `dl-1425.bin` 时自动降级静音运行）。核心对 M68K (`cps_m68k_*`)、Z80 (`cps_z80_*`) 及 `miniz` inflate/crc32 (`cps_tinfl_*`/`cps_mz_*`) 实施全量符号隔离，大块静态工作区移入 `EXT_RAM_BSS_ATTR`，退出时通过 `cps_shutdown()` 全量释放动态内存；输出本机 RGB565 横屏 `384×224`（PPA 无损 2× 缩放至 `768×448`）及竖屏 `224×384`（PPA Q4 1.25× 缩放至 `280×480`）与 48 kHz 立体声（YM2151 + OKI6295 / QSound HLE），支持 93C46 EEPROM / M48T35 NVRAM `.sav` 持久化；6 键格斗按键映射为 `A/B/X/Y/L/R`，热键同街机约定（`L+R+Select` 暂停、`L+R+Start` 保存并返回目录）。

## 主机侧验证

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Debug
cmake --build build-host -j$(nproc)
ctest --test-dir build-host --output-on-failure
```

新增核心支持 `.ws` / `.wsc`（上限 8 MiB）、`.ngp` / `.ngc` / `.ngpc`（上限 4 MiB）、`.a78`（上限 1 MiB）。WS 横屏为 224×144、竖屏逆时针旋转为 144×224，以原生 75.47 Hz 执行；NGP 为 160×152 / 60 Hz；Atari 7800 支持 NTSC 60 Hz 与 PAL 50 Hz，可见区超过 240 行时居中裁剪。三者共用现有显示缩放回退缓冲，输出 48 kHz 双声道音频，不加载原厂 BIOS。

测试涵盖目录边界、100 次核心创建/销毁、按键、RGB565、WS 立体声、SRAM/Flash 往返及分配计数。真实开源 ROM 保留在仓库外，可用以下命令强制运行全部六大平台的七款游戏各 120 帧，并校验末帧非黑屏、多颜色及音频回调：

```sh
S31_REQUIRE_OPEN_ROMS=1 S31_OPEN_ROM_DIR=/tmp/ccn-open-roms ctest --test-dir build-host --output-on-failure -V
```

默认从 `/tmp/ccn-open-roms` 读取 `doukutsu-en.gen`、`spritepriority.ws`、`144p-test-ws.wsc`、`Stargunner.ngc`、`bforest-mgcdemo.a78`、`snake.lnx`、`PinkWall.sfc`。仅目录缺失且未设置 `S31_REQUIRE_OPEN_ROMS` 时跳过；目录存在但缺少任一 ROM 会失败。真实兼容性、帧率和显示音频质量仍需 S31 实板验收。

新增 `snake.lnx` 来自 `42Bastian/lynx_hacking`（Apache-2.0，262,208 B），`PinkWall.sfc` 来自 `BrunoRNS/pinkwall-showcase`（GPL-3.0，1,048,576 B）。本轮使用的七款 ROM 校验值如下，文件本身不入库：

| 文件 | 平台 | SHA256 |
| --- | --- | --- |
| `doukutsu-en.gen` | MD | `053ed9009b47512972d7fd0954f3c251774422be8be6eb8df90f39fe22b50061` |
| `spritepriority.ws` | WS | `a222ed50ae977bcd1ac9bbf66c35b57e589e49b7594a21d07a5eddf899335173` |
| `144p-test-ws.wsc` | WSC | `0705d10ddcfd078486613f66665e0035d44291a7f526d4d972f65ef083d1695f` |
| `Stargunner.ngc` | NGPC | `089e2d9520dc2f84d34a33b1dfa1710eb9a429d90b3b0a195a06ccab89c9022f` |
| `bforest-mgcdemo.a78` | Atari 7800 | `38411b9ca983e469968a4817f081286d7cb1f5c1c41400e5425fd2935fe41f33` |
| `snake.lnx` | Atari Lynx | `71eda057bbbf1ed20a32b71dfdece57656ce73b3cc4b4500fa08c7515783388a` |
| `PinkWall.sfc` | SFC/SNES | `c25a17c65669fe1e42de535790ae2a03176e26b6b8432bfe568ffde824142ddc` |

ASan 全量验证可在仓库外构建；生命周期测试同时检查 C 分配计数，Lynx 还将 C++ `new/delete` 纳入跟踪：

```sh
cmake -S . -B /tmp/s31-game-batch2-asan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS="-fsanitize=address -fno-omit-frame-pointer -fno-pie" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer -fno-pie" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address -no-pie"
cmake --build /tmp/s31-game-batch2-asan -j$(nproc)
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 S31_REQUIRE_OPEN_ROMS=1 \
  S31_OPEN_ROM_DIR=/tmp/ccn-open-roms \
  ctest --test-dir /tmp/s31-game-batch2-asan --output-on-failure -V
```

当前沙箱禁止 `ptrace`，LeakSanitizer 无法执行线程扫描，因此此环境关闭 `detect_leaks`，用反复创建/销毁和分配跟踪检查释放；ASan 的越界、释放后使用和分配/释放类型检查仍开启。在允许 `ptrace` 的普通主机上可改为 `detect_leaks=1` 补跑。

## S31 USB0 烧录

本板烧录口是 Type-C 上的 CH340C，对应 ESP32-S31 UART0。Linux 通常枚举为 `/dev/ttyUSB0`；它不是 USB Type-A Host 口。烧录前按住 BOOT（GPIO61），点按 RESET，再释放 BOOT。

```sh
export IDF_PATH=/home/yjh/esp/esp-idf-master
export PATH=/home/yjh/.espressif/tools/riscv32-esp-elf/esp-16.1.0_20260609/riscv32-esp-elf/bin:$PATH
idf.py --preview -B build-s31 -DIDF_TARGET=esp32s31 -p /dev/ttyUSB0 -b 2000000 flash
idf.py --preview -B build-s31 -DIDF_TARGET=esp32s31 -p /dev/ttyUSB0 monitor
```

Flash 为 16MiB，factory 应用分区为 8MiB（`0x10000..0x810000`），FAT 数据区为 `0x7F0000` 字节（`0x810000..0x1000000`）。构建后也可生成一个从地址 `0x0` 一次写入的合并镜像：

```sh
python -m esptool --chip esp32s31 merge-bin --flash-mode dio --flash-freq 80m \
  --flash-size 16MB -o build-s31/s31_game_merged.bin \
  0x2000 build-s31/bootloader/bootloader.bin \
  0x8000 build-s31/partition_table/partition-table.bin \
  0x10000 build-s31/s31_game.bin
python -m esptool --chip esp32s31 -p /dev/ttyUSB0 -b 2000000 \
  --before default-reset --after hard-reset --no-stub write-flash 0x0 \
  build-s31/s31_game_merged.bin
```

ESP32-S31 不能省略 bootloader 和分区表直接把 ESP-IDF 应用链接到 `0x0`；合并镜像只是把三者封装成一个从 `0x0` 写入的文件。

如果设备枚举名称不同，使用 `ls /dev/serial/by-id/` 找到 CH340 对应的稳定路径后替换 `/dev/ttyUSB0`。关闭 monitor 后再执行 flash，避免串口被占用。Type-A 口用于 USB Host 手柄/Hub，不要把它当作下载口。

## 临时串口传文件工具

固件在游戏目录界面监听 UART0，可将单个不超过 8MiB 的测试文件写到 SD 卡 `/roms/`。先关闭 `idf.py monitor`，安装 `pyserial` 后执行：

```sh
python -m pip install -i https://pypi.tuna.tsinghua.edu.cn/simple pyserial
python tools/s31_serial_put.py --port /dev/ttyUSB0 path/to/test.nes
```

文件名仅支持 ASCII 字母、数字、点、下划线和连字符。工具不会覆盖 SD 卡上的同名文件；传输时必须停留在游戏目录，成功后目录会自动刷新。协议先写 `/sdcard/roms/.s31-upload.part`，长度和 CRC32 校验通过后才改为最终文件名。该工具使用 115200 波特率且没有分块重传，只用于临时传输小文件；失败时可直接重新执行。

CH340 在部分主机上打开串口会复位板卡，工具默认等待 5 秒再发送，可用 `--settle` 调整。测试固件还支持串口运行和停止：

```sh
python tools/s31_serial_cmd.py --port /dev/ttyUSB0 run test_gb.gb
python tools/s31_serial_cmd.py --port /dev/ttyUSB0 stop
```

对应协议为 `S31RUN <filename>` 和 `S31STOP`；只接受 `/sdcard/roms` 根目录下已被目录服务识别的文件。

完整安装、烧录、参数、错误处理和协议说明见 [`tools/README.md`](tools/README.md)。
