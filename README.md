# Music Player 7D

[中文](#中文) · [English](#english) · [下载模块 / Download](https://github.com/EntoncesRMFC/music7d/releases/latest/download/music7d.mo)

## 中文

把 MP3 放进 CF 卡，就能在第一代 Canon EOS 7D 上听歌。播放页是一盘白色磁带，转轴随播放缓缓转动，暂停时停住。开启后台播放后，半按快门就能回去对焦、拍照，拍摄屏右下角会显示正在播放的曲目。

### 安装与更新

已在作者自己的 EOS 7D 上测试。相机使用佳能固件 **2.0.3** 和 Magic Lantern **`lua_fix.2020Dec28.7D203`**（模块 API **7.0**），卡上需有该版本配套的 `7D_203.sym`。

1. 下载 [music7d.mo](https://github.com/EntoncesRMFC/music7d/releases/latest/download/music7d.mo)，复制到 CF 卡的 `ML/MODULES/`。更新时覆盖同名文件。
2. 在卡上创建 `ML/MUSIC/`，把 MP3 直接放进去。播放器最多读取 128 首，按文件名排序。
3. 插卡开机，在 Magic Lantern 的 **Modules** 菜单启用 **music7d**，然后重启相机。
4. 按机身删除键打开 Magic Lantern 菜单，在 **Games → Music Player** 上按 **SET** 开始播放。

### 边拍照边听歌

在 **Games** 菜单中选中 **Music Player**，按 **Q** 打开设置，将 **Background play** 从默认的 **OFF** 改为 **ON**。返回该菜单项，按 **SET** 进入磁带页。

- **拍照**　半按快门收起播放器并对焦，全按拍照。音乐继续，拍摄屏右下角的小窗显示歌名、歌手和已播时间。
- **回看或熄屏**　回看照片、打开菜单或屏幕熄灭时，小窗隐藏，音乐继续。重回拍摄屏后，小窗恢复显示。
- **回到播放器**　再次打开 **Games → Music Player**，即可接着控制当前曲目。要结束播放，在该菜单项按 **Q**，选择 **Stop playback**。
- **录像**　开始录像会停止音乐。录像结束后，需要听歌时手动重新打开播放器。

### 磁带页操作

| 按键 | 功能 |
| --- | --- |
| SET | 暂停或继续 |
| 左 / 右 | 上一首 / 下一首 |
| 上 / 下 | 调高 / 调低音量（1–8 档） |
| Q | 依次切换顺序播放、列表循环、单曲循环、随机播放 |
| MENU | 返回 ML 菜单。开启后台播放时音乐继续，关闭时停止 |
| 半按快门 | 返回拍摄。是否继续放歌取决于后台播放设置 |

顺序播放（`SEQUENCE`）在列表末尾停止。`REPEAT ALL` 循环整个列表，`REPEAT ONE` 循环当前曲目。切换到 `SHUFFLE` 时，当前曲目计入本轮，每首各播一次再重新洗牌。有两首以上时，两轮交界也会换歌。按左键可回听上一首。

### 看懂播放页

- 歌名和歌手名取自 ID3v2.3 / v2.4 标签，长文本会滚动。缺少标题时显示文件名。机内字体支持 ASCII，中文和重音字母等字符会显示为问号。
- 左上角是相机时间，右上角是剩余电量。两个转轴间的 `LEVEL` 显示音乐信号强弱，暂停时熄灭。
- 进度条旁的 `~` 表示总时长为估算值，变码率 MP3 可能有偏差。`DROPS` 统计播放缓存未及时补满的次数。
- 实测较高音量可能出现破音，偶尔也会卡顿。出现破音时，可以在磁带页按下方向键降低音量。

## English

Copy MP3s to a CF card and play them on the original Canon EOS 7D. The white cassette’s reels turn slowly with the music and stop when you pause. With background playback enabled, half-press the shutter to focus and shoot. A small panel in the lower-right corner of the shooting screen shows what’s playing.

### Install or update

Tested on the author’s EOS 7D with Canon firmware **2.0.3** and Magic Lantern **`lua_fix.2020Dec28.7D203`** (module API **7.0**). The card needs the matching `7D_203.sym` from that Magic Lantern build.

1. Download [music7d.mo](https://github.com/EntoncesRMFC/music7d/releases/latest/download/music7d.mo) and copy it to `ML/MODULES/` on the CF card. To update, replace the existing file.
2. Create `ML/MUSIC/` on the card and put your MP3s directly in it. The player reads up to 128 tracks and sorts them by filename.
3. Insert the card, enable **music7d** in Magic Lantern’s **Modules** menu, and restart the camera.
4. Press the camera’s Delete button to open Magic Lantern. Highlight **Games → Music Player** and press **SET** to play.

### Listen while taking photos

In **Games**, highlight **Music Player** and press **Q** to open its settings. Change **Background play** from **OFF** (the default) to **ON**. Return to the menu entry and press **SET** to open the cassette screen.

- **Take a photo.** Half-press the shutter to leave the player and focus, then press fully to shoot. Music continues. The panel shows the title, artist, and elapsed time.
- **Review photos or turn off the display.** The panel hides during image review, in menus, and while the screen is off. Music continues, and the panel reappears when you return to the shooting screen.
- **Return to the player.** Open **Games → Music Player** again to control the current track. To stop playback completely, highlight the menu entry, press **Q**, and choose **Stop playback**.
- **Record a movie.** Starting a recording stops the music. Open the player manually when you want to listen again.

### Cassette controls

| Button | Action |
| --- | --- |
| SET | Pause or resume |
| Left / Right | Previous / next track |
| Up / Down | Raise / lower the volume (levels 1–8) |
| Q | Cycle through sequence, repeat all, repeat one, and shuffle |
| MENU | Return to the ML menu. Music continues if background playback is on and stops if it is off |
| Half-press shutter | Return to shooting. The background playback setting determines whether the music continues |

`SEQUENCE` stops at the end of the list. `REPEAT ALL` loops the list and `REPEAT ONE` loops the current song. When you switch to `SHUFFLE`, the current track counts as the first of the round. Each track plays once before the next shuffle. With at least two tracks, the first song in a new round differs from the last song in the previous round. Press Left to revisit the previous track.

### Reading the display

- Long titles and artist names scroll. The player reads ID3v2.3 / v2.4 tags and uses the filename when a title is missing. The camera font supports ASCII. Other characters, including accented letters, appear as question marks.
- The camera clock is at the top left and the battery level at the top right. The `LEVEL` meter between the reels follows the music and goes dark when paused.
- A `~` beside the progress bar marks an estimated duration. The estimate can be off for variable-bitrate MP3s. `DROPS` counts playback buffer underruns.
- Higher volumes can distort on the tested camera, and playback occasionally stutters. If you hear distortion, press Down on the cassette screen to lower the volume.

## 从源码构建 / Build from source

需要 GNU Make 和带 C 头文件的 Arm GNU Toolchain。在 Bash 中打开仓库目录并运行以下命令。

Use GNU Make and the Arm GNU Toolchain with C headers installed. Run this from the repository root in Bash.

```sh
make
```

输出文件 / Output file — `build/music7d.mo`

若工具链未加入 PATH，可指定前缀。Windows 用户可在 Git Bash 中将 `make` 换为 `mingw32-make`。

If the toolchain is outside your PATH, specify its prefix. On Windows, use `mingw32-make` from Git Bash.

```sh
make CROSS_COMPILE=/path/to/bin/arm-none-eabi-
```

## 许可与来源 / License and credits

- 播放器采用 GPL-2.0 许可证。The player is licensed under GPL-2.0. [LICENSE](LICENSE)
- 定点 MP3 解码由 libmad 提供。Fixed-point MP3 decoding uses libmad. [Upstream revision](https://github.com/sezero/libmad/tree/486f902c6c686eafced3450851849527e29bc7f6) · [Copyright](libmad/COPYRIGHT) · [License](libmad/COPYING)
- 仓库包含构建所需的 Magic Lantern 头文件。The bundled Magic Lantern headers come from `lua_fix` revision `7e5067c0a8cf25b0581f3bed89a43ab3ef2695cb`. [Magic Lantern](https://www.magiclantern.fm/) · [Bundled headers and license](vendor/magic-lantern)
