#include "driver/vision/vision_config.h"

const vision_runtime_config_t g_vision_runtime_config = {
    // ==================== 参数区域 0: 相机采集初始化 ====================
    .camera_device = "/dev/video0",
    .camera_capture_width = 320,
    .camera_capture_height = 240,
    .camera_capture_fps = 90,

    // ==================== 参数区域 3: 网页发送 ====================
    // 说明：发送相关参数集中在最前，包含逐飞助手、UDP 视频、TCP 状态上报。
    // 网页图传支持灰度/二值/彩图三路，格式可选 JPEG/PNG/BMP。
    // 图传输出模式：
    // 0=binary 二值图，1=gray 灰度图(带线)，2=rgb565 彩图。
    .send_mode = 2,
    // 图传发送上限帧率，0 表示不限速。
    .send_max_fps = 60,
    // 检测总开关：true 时开启红色矩形检测。
    .infer_enabled = true,
    // NCNN 子开关：false 时只跑红色检测，不做 NCNN 推理。
    .ncnn_enabled = false,
    // 逐飞客户端发送开关。
    .client_sender_enabled = false,

    // ==================== 网页端 UDP 视频发送配置 ====================
    // UDP 网页图传总开关。
    .udp_web_enabled = true,
    // UDP 网页图传发送上限帧率，0 表示不限速。
    .udp_web_max_fps = 30,
    // 是否向网页端发送灰度图。
    // 当前网页端可用该灰度图结合 TCP 下发的 otsu_threshold 自行实时二值化。
    // 若目标是“本地复算尽量贴近主板”，优先开这个。
    .udp_web_send_gray_jpeg = false,
    // 灰度图格式：0=JPEG，1=PNG，2=BMP。
    // 当前保持 JPEG，不改变现有配置行为。
    .udp_web_gray_image_format = VISION_WEB_IMAGE_FORMAT_JPEG,
    // 是否向网页端发送二值图。
    // 当前需求为停发二值图，因此默认关闭。
    // 推荐继续保持关闭，除非临时想单独观察二值结果。
    .udp_web_send_binary_jpeg = false,
    // 二值图格式：0=JPEG，1=PNG，2=BMP。
    // 当前保持 JPEG，不改变现有配置行为。
    .udp_web_binary_image_format = VISION_WEB_IMAGE_FORMAT_JPEG,
    // 是否向网页端发送原始 BGR 彩图。
    // 若目标是“网页主要看彩图”，开这个；网页侧可在没有灰度图时自行转灰度。
    .udp_web_send_rgb_jpeg = true,
    // 彩图格式：0=JPEG，1=PNG，2=BMP。
    // 当前保持 JPEG，不改变现有配置行为。
    .udp_web_rgb_image_format = VISION_WEB_IMAGE_FORMAT_PNG,
    // ==================== 网页端 TCP 状态发送总开关 ====================
    // TCP 状态上报开关。
    .udp_web_tcp_enabled = true,

    // ==================== 网页端网络地址配置 ====================
    // 电脑端接收服务 IP。
    .udp_web_server_ip = "172.21.79.179",
    // 电脑端 UDP 视频端口。
    .udp_web_video_port = 10000,
    // 电脑端 TCP 状态端口。
    .udp_web_meta_port = 10001,
    // 逐飞助手独立 UDP 通道开关。
    .assistant_udp_enabled = false,
    // 逐飞助手接收端 IP。
    .assistant_server_ip = "172.21.79.138",
    // 逐飞助手接收端端口。
    .assistant_server_port = 8899,

    // ==================== 参数区域 1: 视觉处理 ====================
    // 说明：视觉处理链参数（迷宫法、去畸变、IPM 边界/中线后处理）集中在这里。
    // ROI 抓图模式：检测到红框后周期性保存推理 ROI。
    .roi_capture_mode = false,
    // 去畸变开关：true=启用标定参数矫正，false=原图直通。
    .undistort_enabled = false,

    // ==================== 参数区域 4: 网页状态扩展 ====================
    .cpu_monitor_enabled = true,
};

const vision_processor_config_t g_vision_processor_config = {
    // ==================== 视觉处理器内部参数 ====================
    // OTSU 策略：true=按需 OTSU，false=先生成整图二值图。
    .demand_otsu_enable = true,
    // 按需 OTSU 时是否保留整图二值缓存，便于调试和发送。
    .demand_otsu_keep_full_binary_cache = true
};
