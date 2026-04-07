# `pc_receiver_local_compute` 环境安装说明

本文总结目录 [tools/pc_receiver_local_compute](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute) 在本地运行和可选 WASM 重编时需要的环境、命令行和版本要求。

## 1. 这个工具到底需要哪些环境

这个目录分成两层：

1. 仅运行本地接收器
   作用：接收车端 UDP 图像和 TCP 状态，在浏览器里做本地展示和骨架级本地计算。
   需要：`Node.js + npm`

2. 重编 WebAssembly 视觉桥
   作用：把 `wasm_bridge` 下的 C/C++ 桥接代码重新编译成 `vision_pipeline.js/.wasm`
   需要：`Node.js + npm + CMake + Emscripten + OpenCV`

如果你只是想把接收器跑起来，通常不需要安装 Python，也不需要先装交叉编译工具链。

## 2. 仓库里能明确读出的版本要求

这些是仓库里能直接确认的要求：

- `Node.js >= 10.0.0`
  来源：`ws@8.20.0` 的 `engines.node`，见 [package-lock.json](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/package-lock.json)
- `ws = 8.20.0`
  来源：锁文件，见 [package-lock.json](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/package-lock.json)
- `CMake >= 3.16`
  来源：`wasm_bridge/CMakeLists.txt` 首行，见 [CMakeLists.txt](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/wasm_bridge/CMakeLists.txt)
- `C++17` / `C11`
  来源：同一个 `CMakeLists.txt`
- 需要可用的 `emcmake`、`emcc`
  来源：构建脚本 [build_wasm.sh](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/build_wasm.sh)
- `OpenCV`
  来源：`wasm_bridge/CMakeLists.txt` 里 `find_package(OpenCV QUIET)`，并且 `vision_pipeline` 目标只在 `OpenCV_FOUND` 时启用

## 3. 推荐版本

仓库没有把下面这些版本钉死，但为了稳定，建议这样选：

- `Node.js 18 LTS` 或 `Node.js 20 LTS`
- `npm 9` 或 `npm 10`
- `CMake 3.16+`
- `Emscripten/emsdk` 使用当前稳定版
- `OpenCV 4.x`

说明：

- 工程里只声明了 Node 最低 `>=10`，但现在更推荐直接上 `18/20 LTS`
- `package-lock.json` 是 `lockfileVersion: 3`，这和新版本 npm 更匹配

## 4. 仅运行接收器时的最小安装

### 4.1 Ubuntu/Debian 安装命令

如果系统里还没有 Node.js，推荐直接装 LTS：

```bash
sudo apt update
sudo apt install -y curl ca-certificates
curl -fsSL https://deb.nodesource.com/setup_20.x | sudo -E bash -
sudo apt install -y nodejs
```

检查版本：

```bash
node -v
npm -v
```

### 4.2 安装项目依赖

进入目录：

```bash
cd /home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute
```

推荐使用锁文件安装：

```bash
npm ci
```

如果只是临时装，也可以：

```bash
npm install
```

### 4.3 启动命令

```bash
npm run dev
```

或：

```bash
npm start
```

这两个脚本本质上都会执行：

```bash
node server.js
```

来源见 [package.json](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/package.json)。

## 5. 默认端口和环境变量

默认绑定配置来自 [server.js](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/server.js)：

- `BIND_HOST=0.0.0.0`
- `UDP_PORT=11000`
- `TCP_PORT=11001`
- `HTTP_PORT=8180`

默认启动后可访问：

- UDP 接收：`0.0.0.0:11000`
- TCP 接收：`0.0.0.0:11001`
- HTTP 页面：`http://0.0.0.0:8180/`
- WebSocket：`ws://0.0.0.0:8180/`

如果需要改端口，可以这样启动：

```bash
BIND_HOST=0.0.0.0 UDP_PORT=10000 TCP_PORT=10001 HTTP_PORT=8180 npm run dev
```

## 6. 如果要重编 WASM，需要额外安装什么

只有在你需要重新生成以下文件时，才需要这一套环境：

- `tools/pc_receiver_js/public/wasm/vision_pipeline.js`
- `tools/pc_receiver_js/public/wasm/vision_pipeline.wasm`

构建入口脚本是 [build_wasm.sh](/home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute/build_wasm.sh)。

### 6.1 Ubuntu/Debian 额外依赖

```bash
sudo apt update
sudo apt install -y git cmake python3 make
sudo apt install -y libopencv-dev
```

说明：

- `cmake` 是必须的
- `python3` 是 `emsdk` 常见依赖之一
- `make` 用于 `cmake --build`
- `libopencv-dev` 提供 `find_package(OpenCV)` 所需的本机 OpenCV 开发环境

### 6.2 安装并激活 Emscripten

如果你还没有 `emsdk`：

```bash
cd ~
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
./emsdk install latest
./emsdk activate latest
source ./emsdk_env.sh
```

验证：

```bash
emcc -v
emcmake --version
```

### 6.3 OpenCV 路径

`build_wasm.sh` 会这样调用：

```bash
emcmake cmake -S "$BRIDGE_DIR" -B "$BUILD_DIR" -DOpenCV_DIR="${OpenCV_DIR:-}"
```

也就是说：

- 如果系统能自动找到 OpenCV，可以不显式传
- 如果找不到，可以先设置 `OpenCV_DIR`

示例：

```bash
export OpenCV_DIR=/usr/lib/x86_64-linux-gnu/cmake/opencv4
```

实际路径请以你机器上的 OpenCV 安装位置为准。

### 6.4 构建命令

```bash
cd /home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300
bash tools/pc_receiver_local_compute/build_wasm.sh
```

构建脚本会做这些事：

1. 检查 `emcmake` 和 `emcc`
2. 用 `emcmake cmake` 配置 `wasm_bridge`
3. 执行 `cmake --build`
4. 复制产物到 `tools/pc_receiver_js/public/wasm`
5. 用 `node wasm_sync_meta.js` 生成同步元数据

## 7. 推荐的一套完整命令

### 7.1 只运行本地接收器

```bash
cd /home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300/tools/pc_receiver_local_compute
npm ci
npm run dev
```

### 7.2 运行前自检

```bash
node -v
npm -v
```

### 7.3 需要重编 WASM 时

```bash
cd ~/emsdk
source ./emsdk_env.sh

cd /home/angela/LoongCar/LS2K0300_Library-2k0300_99pi_wifi/Example/Motherboard_Demo/smartcar_ls2k0300
export OpenCV_DIR=/usr/lib/x86_64-linux-gnu/cmake/opencv4
bash tools/pc_receiver_local_compute/build_wasm.sh
```

## 8. 常见问题

### 8.1 `npm run dev` 提示找不到模块

先执行：

```bash
npm ci
```

### 8.2 `build_wasm.sh` 提示 `Emscripten toolchain not found`

说明当前 shell 里没有激活 emsdk，先执行：

```bash
source ~/emsdk/emsdk_env.sh
```

### 8.3 `OpenCV not found`

先安装本机 OpenCV 开发包，或显式设置：

```bash
export OpenCV_DIR=/usr/lib/x86_64-linux-gnu/cmake/opencv4
```

### 8.4 我只是运行页面，需不需要编译 WASM

通常不需要。

当前目录本身的接收器运行只依赖：

- `Node.js`
- `npm`
- `ws`

只有你要更新 `wasm_bridge` 的桥接实现时，才需要 `Emscripten + CMake + OpenCV`。

## 9. 结论

最小可运行环境：

- `Node.js`
- `npm`

推荐运行环境：

- `Node.js 18/20 LTS`
- `npm 9/10`

可选的 WASM 构建环境：

- `CMake >= 3.16`
- `Emscripten`
- `OpenCV 4.x`
- `python3`
- `make`
