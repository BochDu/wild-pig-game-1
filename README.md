# 野猪抢饭 · Wild Boar

一款用 C11 和 SDL2 制作的单屏 2.5D 动作小游戏。你从 **55 斤** 开始，在一片空地上和同一头大野猪抢食。吃东西少量补充体力，保护待消化的食物才能长重；自然恢复体力会消耗已长出的体重。对手从 **150 斤** 开始，最高 **180 斤**；主角最高 **200 斤**。主角首次达到 200 斤后解锁决胜阶段，之后体重回落也不会退出决胜。让对手受撞体力归零或将其顶出空地即可获胜；主角任何阶段被顶出场或受撞体力归零都算失败。决胜阶段双方在同一次对撞中同时力竭，或同一模拟步同时出界，判平局。左右 HUD 分别显示主角与对手的体重、体力。

## 怎么玩

| 操作 | 按键 |
| --- | --- |
| 开始 | `Enter`、`WASD`、方向键或点击窗口 |
| 结算后返回主界面 | `Enter`，再次按 `Enter` 开始新游戏 |
| 移动 | `WASD` 或方向键 |
| 切换中文／English | `F2`（默认中文） |
| 朝当前方向冲刺／顶撞 | `Space` 或 `Shift` |
| 吃附近的食物 | 靠近食物后停下，自动进食；移动或冲刺会打断 |
| 暂停／继续 | `Esc` |
| 立即开新一局 | `R` |

小野猪起步、刹车和转向更快。主角平跑速度随体重从 5.15 降至 4.5 游戏单位/秒；体重越高，冲刺起速越慢，但冲得更久，最高冲刺速度和顶撞力量也更大。对手平跑追击约 4.1～4.3 游戏单位/秒，冲刺前预警约 0.52 秒。双方冲刺需要至少 18 点体力，通常消耗 18 点，但主动消耗最低保留 1 点；只有受冲撞或擦撞才会扣至 0。冲刺从当前速度开始加速，中途不能转向。冲撞取决于接触时的速度和体重，即使到 200 斤，贴脸才冲也可能顶不过大野猪。体力伤害是在击退力度对应的基础伤害上加成 10%，不会再额外放大击退。决胜阶段冲撞动量相近时双方均受到伤害，动量优势明显时则由强势一方占优。

莓果、苹果、橡果分别补充 9、13、6 点体力，待消化增重分别为 10、13、17 斤。主角停稳时自然恢复 1.6 点体力/秒，对手非冲刺时恢复 3.1 点/秒；冲刺或受击硬直后需等待约 1.25 秒。每自然恢复 4 点体力消耗 1 斤体重，最低分别为 40、120 斤；达到下限后只能依靠进食补充体力。食物本身的少量补给不消耗体重。决胜阶段体重下降仍会影响冲撞力量，但不会撤销决胜资格。

双方体型越大，吃完同一种食物越快。开局小猪吃莓果、苹果、橡果约需 0.67、1.05、1.28 秒；开局大野猪约需 0.37、0.58、0.70 秒。小猪前期需要留出更长的安全窗口，来不及吃橡果时可以先抢莓果。

双方进食后仍以每秒 2 斤逐步增重，连续进食只增加待消化量，不会加速消化。HUD 体重条的绿色段表示尚未消化的量。被撞会损失体力、丢掉仍未消化的食物，但不直接扣已经长出的体重。

场地为同心双圈：内圈半径 4.8，外缘半径 6.4（游戏单位）。内圈不触发场地减重；双方中心进入 1.6 单位宽的外圈，每秒额外减重 5 斤，不扣体力，也不低于各自最低体重。即使还在消化，外圈每秒仍净减约 3 斤（不计自然回体力的消耗，且未到体重下限）。内圈线不挡移动，最外缘仍可被顶出场。部分食物在外圈，拿到后尽快回内圈能减少损失。

相同冲撞速度下，体重差越不利，受到的击退和体力损失越大；高速侧向擦撞以及碰撞范围外很近的掠过，至少扣除同等速度和体重下正面命中一半的体力，击退仍较弱；彻底躲开则不受伤。对手也会进食、消化增重和损失体力，体力不足时无法冲刺。前期追击较紧，对手会绕过障碍寻找冲锋角度。冲锋前地面会出现预警，可以绕开，趁它收势时抢食。每局的石头和树木在安全范围内随机偏移，主界面有独立的环境动画；开局时菜单滑出、HUD 滑入，场地始终可见。

## 构建与运行

### 1. 安装依赖

需要 Git、CMake 3.16+ 和 C/C++ 工具链（游戏使用 C11）。仓库不内置工具链安装包。

- **Windows**：安装 [Git for Windows](https://git-scm.com/install/windows) 和 [CMake](https://cmake.org/download/)（建议选新版并加入 `PATH`），再任选一种编译器：
  - [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/)：勾选「使用 C++ 的桌面开发」（含 MSVC 和 Windows SDK），不需要安装完整的 Visual Studio。
  - [WinLibs（MinGW-w64 GCC）](https://winlibs.com/#download-release)：解压后把 `mingw64\bin` 加入 `PATH`，在新终端确认 `gcc` 和 `mingw32-make` 可用。
- **Ubuntu / Debian**（X11 或 XWayland 桌面）：安装 GCC、Make 和基本窗口开发包。其他图形后端见 [SDL2 Linux 构建说明](https://wiki.libsdl.org/SDL2/README-linux#build-dependencies)；在 WSL 中打开游戏窗口需要 [WSLg](https://learn.microsoft.com/zh-cn/windows/wsl/tutorials/gui-apps) 等可用的图形环境。

```sh
sudo apt update
sudo apt install git cmake build-essential pkg-config libx11-dev libxext-dev
```

### 2. 浅克隆仓库

[SDL2](https://github.com/libsdl-org/SDL/tree/release-2.30.x) 由仓库锁定版本，随 `3rd/SDL` 子模块下载并参与构建，不用另装 SDL2、复制 DLL 或下载游戏素材。推荐同时浅克隆主仓库和子模块，避免拉取旧安装包和完整历史：

```sh
git clone --depth 1 --recurse-submodules --shallow-submodules https://github.com/BochDu/wild-pig-game-1.git
cd wild-pig-game-1
```

如果已经克隆但提示 `SDL is missing`，在项目目录运行 `git submodule update --init --recursive --depth 1`。不要用 GitHub 的 `Download ZIP` 代替克隆，ZIP 不包含子模块源码。

### 3. 启动游戏

在项目目录运行对应脚本，脚本会构建并启动 Release 版本：

- **Windows（PowerShell）**：`.\auto_run.bat`。如果选的是 WinLibs，首次构建前先在同一个终端运行 `$env:CMAKE_GENERATOR = 'MinGW Makefiles'`。
- **Linux / WSL**：`bash auto_run.sh`。

### 手动构建和测试（可选）

```sh
cmake -S . -B build/game -DCMAKE_BUILD_TYPE=Release
cmake --build build/game --config Release
cmake -E chdir build/game ctest -C Release --output-on-failure
```

Windows 使用单配置生成器时，直接打开 `build/game/pig.exe`；使用 Visual Studio 等多配置生成器时，打开 `build/game/Release/pig.exe`。Linux 运行 `./build/game/pig`。

给可执行文件加 `--benchmark` 参数（例如 `./build/game/pig --benchmark`），可测量固定 1080p 菜单场景的渲染帧耗时。它不等待垂直同步或窗口呈现，包含单像素同步回读；比较时应使用相同机器、渲染后端和 Release 构建。实际游戏帧率还取决于场景、模拟、窗口呈现及显示器刷新率。

## 代码结构

- `src/game/`：固定步长模拟、冲撞与体力、食物与消化、大野猪行为。不依赖 SDL。
- `src/platform/`：SDL 窗口、键盘事件、暂停、固定步长驱动和离屏截图入口。
- `src/view/`：斜视投影、场景深度排序、程序化美术、HUD 和菜单。只读游戏状态。
- `tests/`：规则回归测试。CTest 另外通过 SDL 虚拟视频驱动验证双语渲染和键盘事件。

中文界面使用内置的 Noto Sans SC 位图子集，不需要玩家安装字体。修改中文文案后，在已安装 Noto Sans SC 的 Windows 上运行 `python resources/generate_cjk.py` 更新字形。字体许可见 `resources/OFL-Noto-Sans-SC.txt`。

原项目贡献者：BochDu、Zidong Fang。
