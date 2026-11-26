# Music Player 7D

[中文](#中文) · [English](#english)

## 中文

Music Player 7D 是第一代 Canon EOS 7D 的 Magic Lantern 机内 MP3 播放器。白色磁带界面会滚动显示较长的歌曲名和歌手名，播放时转轴缓慢转动，暂停时停止。

### 兼容环境

- 第一代 **Canon EOS 7D**，佳能原厂固件 **2.0.3**。
- Magic Lantern **lua_fix**（`lua_fix.2020Dec28.7D203`，模块 API **7.0**）及对应的 `7D_203.sym`。
- 发布文件为实验版模块。目前版本的 MP3 播放器已在一台 7D 上确认(是的，就是我自己的)，鉴于7d是个老古董了，音量高的时候往往会炸音，偶尔卡顿。

### 安装与操作

1. 从 [Releases](https://github.com/EntoncesRMFC/music7d/releases) 下载 `music7d.mo`，复制到 CF 卡的 `ML/MODULES/`。
2. 将 MP3 文件放在 `ML/MUSIC/`，打开 Magic Lantern 的 **Modules** 菜单启用模块，重启相机。
3. 照常按删除键进入ml页面，从 **Games → Music Player** 打开播放器(如果你在canon相机上玩过doom应该知道在哪)。曲目按文件名排序。

| 按键 | 功能 |
| --- | --- |
| SET | 暂停 / 继续 |
| 左 / 右 | 上一首 / 下一首 |
| 上 / 下 | 调节音量 |
| Q | 切换顺序播放、列表循环、单曲循环 |
| MENU | 退出播放器 |

歌曲信息来自 ID3v2 标签，标题缺失时显示文件名。相机字体的显示范围为 ASCII，其他的显示为‘??’，比如Beyoncé就会显示为Beyonc??。总时长前的 `~` 表示估算值，变码率文件可能存在偏差。`DROPS` 是播放缓存不足次数。

### 从源码构建

使用 GNU Make 和带 C 头文件的 Arm GNU Toolchain（`arm-none-eabi-gcc`）。在 Bash 或兼容环境下运行：

```sh
make
```

输出为 `build/music7d.mo`。工具链未加入 PATH 时，可使用 `make CROSS_COMPILE=/path/to/bin/arm-none-eabi-`。Windows 可在 Git Bash 中调用 `mingw32-make`。仓库包含构建所需的 Magic Lantern API 头文件。

### 许可证与来源

- 播放器使用 GPL-2.0。许可证见 [LICENSE](LICENSE)。
- 定点 MP3 解码使用 [libmad](https://github.com/sezero/libmad/tree/486f902c6c686eafced3450851849527e29bc7f6)。原始版权声明和许可证见 [COPYRIGHT](libmad/COPYRIGHT) 和 [COPYING](libmad/COPYING)。
- [Magic Lantern](https://www.magiclantern.fm/) 头文件来自 `lua_fix` 变更集 `7e5067c0a8cf25b0581f3bed89a43ab3ef2695cb`，保留在 [vendor/magic-lantern](vendor/magic-lantern)。

## English

Music Player 7D is an on-camera MP3 player for the original Canon EOS 7D running Magic Lantern. The white cassette interface scrolls long track and artist names. The reels turn slowly during playback and stop when paused.

### Compatibility

- The original **Canon EOS 7D** with Canon firmware **2.0.3**.
- Magic Lantern **lua_fix** (`lua_fix.2020Dec28.7D203`, module API **7.0**) and its matching `7D_203.sym`.
- This is an experimental module. I've tested MP3 playback with this version on one 7D (yes, my own). The 7D is an old camera by now, so the audio tends to distort at higher volumes and playback can occasionally stutter.

### Installation and controls

1. Download `music7d.mo` from [Releases](https://github.com/EntoncesRMFC/music7d/releases) and copy it to `ML/MODULES/` on your CF card.
2. Put your MP3 files in `ML/MUSIC/`, enable the module in Magic Lantern's **Modules** menu, and restart the camera.
3. Press the Delete button as usual to open the Magic Lantern menu, then go to **Games → Music Player**. If you've played Doom on a Canon camera, you probably know where to look. Tracks are sorted by filename.

| Button | Action |
| --- | --- |
| SET | Pause / resume |
| Left / Right | Previous / next track |
| Up / Down | Adjust volume |
| Q | Switch between sequential playback, repeat all, and repeat one |
| MENU | Exit the player |

Track information comes from ID3v2 tags. The player shows the filename if no title is available. The camera font supports ASCII, so characters outside that range appear as question marks. For example, `Beyoncé` appears as `Beyonc??`. A `~` before the total duration indicates an estimate, which can be off for variable-bitrate files. `DROPS` counts playback buffer underruns.

### Building from source

Use GNU Make and the Arm GNU Toolchain (`arm-none-eabi-gcc`) with C headers installed. Run this in Bash or a compatible shell.

```sh
make
```

The build produces `build/music7d.mo`. If the toolchain is outside your PATH, run `make CROSS_COMPILE=/path/to/bin/arm-none-eabi-`. On Windows, you can run `mingw32-make` from Git Bash. The repository includes the Magic Lantern API headers required for the build.

### License and credits

- The player is licensed under GPL-2.0. See [LICENSE](LICENSE).
- The player uses [libmad](https://github.com/sezero/libmad/tree/486f902c6c686eafced3450851849527e29bc7f6) for fixed-point MP3 decoding. See [COPYRIGHT](libmad/COPYRIGHT) and [COPYING](libmad/COPYING) for the original copyright notice and license.
- The [Magic Lantern](https://www.magiclantern.fm/) headers in [vendor/magic-lantern](vendor/magic-lantern) come from `lua_fix` changeset `7e5067c0a8cf25b0581f3bed89a43ab3ef2695cb`.
