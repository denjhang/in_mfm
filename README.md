# in_mfm

A standalone x86 input plugin for MFMP ringtones, tested with XMPlay 4.0.0.1. The release needs only one DLL.

[下载 Windows x86 版](https://github.com/denjhang/in_mfm/releases/download/v1.1.1/in_mfm-v1.1.1-x86.zip) · [单独下载 DLL](https://github.com/denjhang/in_mfm/releases/download/v1.1.1/in_mfm.dll) · [版本与校验值](https://github.com/denjhang/in_mfm/releases/tag/v1.1.1)

## 在 XMPlay 播放 MFM

1. 退出 XMPlay。如果已经有 `in_mfm.dll`，先将旧版移到播放器目录之外。
2. 把压缩包中的 `Plugins/in_mfm.dll` 放进 XMPlay 的 `Plugins` 目录。
3. 首次使用请先调低音量。重新启动 XMPlay，拖入本地 `.mfm` 或 `.mfmp` 文件。插件会自动调整响度，播放器仍控制最终音量和声像。

卸载时退出播放器并移走这个 DLL 即可。插件使用 Winamp 2 输入接口，支持中文文件名、暂停、前后定位和曲终切换。目前只实测了 32 位 XMPlay，其他宿主的兼容性待验证。

### 均衡器与破音

v1.1.1 提高了混音、混响和重采样的内部精度，修复大音量合奏时 16 位回绕造成的爆音。声音离开插件后，播放器的均衡器或其他效果还会改变电平。默认保留原来的播放响度。如果使用多段提升的均衡器，可以在 DLL 同目录新建 `in_mfm.ini`，写入以下内容并重启播放器。此例为后续处理预留 10 dB，可填 0 至 18 的整数。没有提升时用 0 即可。

```ini
[Playback]
HeadroomDB=10
```

## 音色与格式

独立 C 核心将 `trac` 事件和 `wave` 采样混合为 44.1 kHz、16 位双声道 PCM。公开版使用[自制音色](C-Player/voices.py)，通过加法合成、包络和噪声生成 128 个旋律音色及 47 个打击乐音色。另支持 Bank 20 的 32 个键位和已验证的 `ucs` 自定义采样。内置音色、滤波和混响与原机或 Faith 软件有差别。插件不包含原厂音色、原版 DLL 或铃声。播放时无需 Python、模拟器或外部音色文件。

- 新增对 LostRebel 与 Wav2Mfm 样本中三种早期单采样写法的支持。按采样本身的长度播放一次，末尾补齐到 128 帧边界。尚未验证旧手机处理辅助指令时的延迟或循环。
- 识别以 `mfmp` 开头的本地文件，覆盖已测试的 GD87、GD88 等机型铃声。不会接管 SMAF 的 `.mmf` 或 MIDI 的 `.mid`。
- 支持最多 1 MiB、4 轨、1 组采样列表和 1 组自定义音色的已知布局。尚未支持 `exta` 至 `extc` 扩展。遇到无法识别的命令可能拒绝播放。
- [播放端](Winamp-Input/level.h)从 32 位混音估算响度，使用最多约 2.97 秒的前瞻、双声道联动增益和峰值限制。回退时从内存副本重建合成状态，长曲定位可能需要稍等。

## v1.1.1 验证

使用默认余量 0 dB，用独立宿主抓取插件实际输出，在播放器效果和系统音量之前测量。按输入 SHA-256 去重，572 份全部有非零输出，总计 333,590,272 帧。另用重建的 DLL 连续复用插件实例，572 份 PCM 的 SHA-256 全部与首轮一致。[逐文件结果](tests/levels.csv)只含摘要与测量值。

对应的 [DLL 校验值](tests/dll.sha256) 为 `c28a64815a26f5bd0d3902c71e17d1ff406b9f566537f27fda88292c59856a7b`。

| 样本 | 数量 | 响度中位数 | 最高真峰值 | 满幅样本数 |
| --- | ---: | ---: | ---: | ---: |
| 全部 | 572 | −10.5 LUFS | −1.4 dBTP | 0 |
| 其中 GD87、GD88 | 45 | −11.2 LUFS | −1.7 dBTP | 0 |
| 其中社区与工具示例 | 31 | −8.8 LUFS | −1.8 dBTP | 0 |

同频方波对照使用约 998.76 Hz 的非旋律信号，在同一计量条件下取前 4 秒。连续单音测得 in_mfm 为 −7.9 LUFS，in_vgm 0.51.1 默认音量为 −8.43 LUFS。不同曲目的实际响度会随配器和动态变化。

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
