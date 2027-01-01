# in_mfm

A standalone x86 input plugin for MFMP ringtones, tested with XMPlay 4.0.0.1. The release needs only one DLL.

[下载 Windows x86 版](https://github.com/denjhang/in_mfm/releases/download/v1.3.0/in_mfm-v1.3.0-x86.zip) · [单独下载 DLL](https://github.com/denjhang/in_mfm/releases/download/v1.3.0/in_mfm.dll) · [SHA-256 校验值](https://github.com/denjhang/in_mfm/releases/download/v1.3.0/SHA256SUMS.txt) · [更新说明](https://github.com/denjhang/in_mfm/releases/tag/v1.3.0)

## 在 XMPlay 播放 MFM

1. 退出 XMPlay。如果已经有 `in_mfm.dll`，先将旧版移到播放器目录之外。
2. 把压缩包中的 `Plugins/in_mfm.dll` 放进 XMPlay 的 `Plugins` 目录。
3. 首次使用请先调低音量。重新启动 XMPlay，拖入本地 `.mfm` 或 `.mfmp` 文件。插件会自动调整响度，播放器仍控制最终音量和声像。

卸载时退出播放器并移走这个 DLL 即可。插件使用 Winamp 2 输入接口，支持中文文件名、暂停、前后定位和曲终切换。目前只实测了 32 位 XMPlay，其他宿主的兼容性待验证。

### v1.4.0 键盘监视器（源码版）

上方下载链接指向 v1.3.0。当前源码包含固定采样行、整曲筛选、通道配色和乐谱增益估算。

播放 MFM 时会自动打开 **MFM Keyboard**。窗口使用内置像素字形和 Windows GDI，支持缩放、置顶和最小化。

- 点击左上角的 `CHANNEL` 或 `SLOT` 切换视图。默认同时显示和弦和乐器名。GM 名称按程序号标注，曲内自定义音色、特殊库与 ADPCM 分别标识。物理视图列出各槽的通道、音色库、音色号、力度和声像，每页最多 16 行。
- **CHANNEL 逻辑通道** 在打开曲目时确定行数。混合曲保留 16 行波表键盘，下面每个采样来源单列一行 ADPCM，最多 4 行。纯采样曲只列采样行。休止、重触发和定位都不会改变行序。
- 采样行右侧的 `FROM CH01  ID 0` 表示来源为界面第 1 通道，MFM 事件中的通道编号是 0。采样与同来源的波表可以分别静音或独奏。多段采样共用来源时合并显示，N 表示有电平的槽数。要逐个查看，切换到 **SLOT**。
- 逻辑视图点 `ALL / USED` 切换全部行或整曲用到的行。点行号旁的 `+` 或底部的 `+ DETAIL` 可固定查看详情。物理视图保留 `ALL / LIVE` 实时筛选和详情跟随。
- 左键屏蔽一行，第二行的 `CH` 反转全部，先屏蔽目标再反转即可独奏。右键全部恢复。切换视图保留当前声音，在新视图首次操作屏蔽时替换原选择。换曲和关窗清除屏蔽。长曲后段重新混音可能有短暂延迟。
- **点通道右侧的小色块**打开 32 色选择栏。选色立即生效，`DEFAULT` 恢复该通道默认值，`CANCEL`、Esc 或右键取消。颜色写入 DLL 旁的 `in_mfm.ini`，使用 `[ChannelColors]` 下的 `CH01` 至 `CH16`，编号 1 至 32。
- 同一事件通道的键盘、采样进度条和物理槽共用颜色。力度越大，按键与原键面的混色越接近通道原色。重叠同键采用最大力度。屏蔽和独奏仍按各行独立控制。
- 顶栏的 `GAIN` 显示左右声道共用的实际增益，包含插件设置的播放余量。屏蔽或待机时该位置用于显示状态。
- 点击 `PIN` 置顶。
- 关闭监视器后播放继续。要找回窗口，在 XMPlay 齿轮 → Decoders 里双击 **MFMP Input**，或者选中后使用 Config → 显示 / 找回 MFM Keyboard。DLL 旁 `in_mfm.ini` 的 `[Playback]` 下保存自动打开开关 `Keyboard` 和视图选择 `View`。`View=0` 为逻辑通道，`View=1` 为物理槽。

64 个波表槽和 4 个采样槽属于软件解码器。一个音符可能使用两个槽。电平显示屏蔽前的每槽峰值，按宿主播放位置选取约 20 毫秒的记录。

### 乐谱增益与均衡器

插件打开曲目后，先[扫描已解析的事件](C-Player/score.inc)，按力度、主音量、通道音量、声像、同时发声的音符、音色和包络估算左右声道峰值。每个实际使用的波形或采样只检查一次。采样使用解码缓冲中的最小值和最大值。跳过事件之间的空档，启动增益计算不生成整曲 PCM，也无需预先建立曲库索引。

[播放时的峰值保护](Winamp-Input/level.h)对正常播放流保留最多 16 个 128 帧块，约 46 毫秒的音频。它按四倍采样密度估算采样点之间的峰值。发现超出乐谱估计的强音时，左右声道一起平滑降低增益。0.80 满幅为峰值控制目标，再根据 `HeadroomDB` 给播放器音效留余量。音频设备和宿主后续处理仍会影响最终电平。

v1.1.1 提高了混音、混响和重采样的内部精度，修复大音量合奏时 16 位回绕造成的爆音。声音离开插件后，播放器的均衡器或其他效果还会改变电平。默认不额外衰减。如果使用多段提升的均衡器，可以在 DLL 同目录新建 `in_mfm.ini`，写入以下内容并重启播放器。此例为后续处理预留 10 dB，可填 0 至 18 的整数。没有提升时用 0 即可。

```ini
[Playback]
HeadroomDB=10
```

## 音色与格式

独立 C 核心将 `trac` 事件和 `wave` 采样混合为 44.1 kHz、16 位双声道 PCM。公开版使用[自制音色](C-Player/voices.py)，通过加法合成、包络和噪声生成 128 个旋律音色及 47 个打击乐音色。另支持 Bank 20 的 32 个键位和已验证的 `ucs` 自定义采样。内置音色、滤波和混响与原机或 Faith 软件有差别。插件不包含原厂音色、原版 DLL 或铃声。播放时无需 Python、模拟器或外部音色文件。

- 新增对 LostRebel 与 Wav2Mfm 样本中三种早期单采样写法的支持。按采样本身的长度播放一次，末尾补齐到 128 帧边界。尚未验证旧手机处理辅助指令时的延迟或循环。
- 识别以 `mfmp` 开头的本地文件，覆盖已测试的 GD87、GD88 等机型铃声。不会接管 SMAF 的 `.mmf` 或 MIDI 的 `.mid`。
- 支持最多 1 MiB、4 轨、1 组采样列表和 1 组自定义音色的已知布局。尚未支持 `exta` 至 `extc` 扩展。遇到无法识别的命令可能拒绝播放。
- 定位到较早位置时，插件从内存中的文件副本重建合成和电平状态。切换静音时也会重新评估剩余声部，长曲靠后位置可能需要稍等。

## v1.4.0 验证

使用默认余量 0 dB，用独立宿主抓取插件实际输出，在播放器效果和系统音量之前测量。按输入 SHA-256 去重，572 份全部有非零输出，总计 333,590,272 帧。[逐文件测量](tests/levels.csv)包含响度、真峰值及 PCM 摘要。增益算法已改变，早期版本的 PCM 摘要不适用于本版。

波表与 ADPCM 共用通道 0 的对照测试中，分别屏蔽两行，输出与单独渲染另一行的参考 PCM 逐字节一致。[v1.4.0 测试 DLL 的 SHA-256](tests/dll.sha256) 为 `8a4b00dfa863b3ab0d3bb53562d19b806f4dca8755bcbb3b6096c736199de4d3`。

| 样本 | 数量 | 响度中位数 | 最高真峰值 | 满幅样本数 |
| --- | ---: | ---: | ---: | ---: |
| 全部 | 572 | −14.3 LUFS | −1.8 dBTP | 0 |
| 其中 GD87、GD88 | 45 | −16.3 LUFS | −1.8 dBTP | 0 |
| 其中社区与工具示例 | 31 | −10.4 LUFS | −1.9 dBTP | 0 |

历史版本的同频方波对照使用约 998.76 Hz 的非旋律信号，在同一计量条件下取前 4 秒。连续单音测得 in_mfm 为 −7.9 LUFS，in_vgm 0.51.1 默认音量为 −8.43 LUFS。不同曲目的实际响度会随配器和动态变化。

## 从源码构建

使用 Windows、Visual Studio Build Tools 的 MSVC x86 工具链、Windows SDK 和 Python 3.10 或更高版本。只使用 Python 标准库，在构建阶段生成音色和[系数表](C-Player/make_bank.py)。在仓库根目录运行以下命令。

```powershell
.\Winamp-Input\build.cmd
```

脚本会编译 DLL，检查导出和运行时依赖，再运行输入接口、ADPCM、音色、声像和 C API 测试。结果在 `Winamp-Input/build/in_mfm.dll`，不会自动安装。测试只使用代码生成的单音和字节序列。

发布者用 `python package.py dist` 将已验收的 DLL 打包到新目录。打包前会比对上述校验值。不同编译器版本可能生成不同的二进制文件，正常构建和播放均无需执行打包命令。

如已安装 XMPlay，可另外运行隔离测试。将下方目录替换成含有 `xmplay.exe` 的实际目录。脚本在构建目录下新建临时播放器副本，以静音配置验证播放结束、中文标题、定位和中途停止。

```powershell
.\Winamp-Input\xmplay-test.ps1 -PlayerDir 'C:\XMPlay'
.\Winamp-Input\xmplay-test.ps1 -PlayerDir 'C:\XMPlay' -Controls
```

接口参考 [Winamp IN2.H](https://github.com/alexfreud/winamp/blob/community/Src/Winamp/IN2.H)、[OUT.H](https://github.com/alexfreud/winamp/blob/community/Src/Winamp/OUT.H) 和 [in_vgm](https://github.com/vgmrips/vgmplay-legacy/blob/master/in_vgm/in_vgm.c)。
