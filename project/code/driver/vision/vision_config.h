#ifndef VISION_CONFIG_H_
#define VISION_CONFIG_H_

#include "zf_common_headfile.h"

#include <stddef.h>

typedef enum
{
    VISION_WEB_IMAGE_FORMAT_JPEG = 0,
    VISION_WEB_IMAGE_FORMAT_PNG = 1,
    VISION_WEB_IMAGE_FORMAT_BMP = 2
} vision_web_image_format_enum;

typedef struct
{
    // ==================== 参数区域 0: 相机采集初始化 ====================
    // 相机设备节点，例如 /dev/video0。
    const char *camera_device;
    // 相机采集分辨率（当前采图链建议与 UVC_WIDTH/UVC_HEIGHT 保持一致）。
    uint16 camera_capture_width;
    uint16 camera_capture_height;
    // 相机目标帧率（传给 UVC 驱动的 CAP_PROP_FPS）。
    uint16 camera_capture_fps;

    // ==================== 参数区域 3: 网页发送 ====================
    // 包括逐飞助手发送、UDP 视频发送、TCP 状态发送及其字段开关。
    // 图传输出模式：
    // VISION_THREAD_SEND_BINARY / VISION_THREAD_SEND_GRAY / VISION_THREAD_SEND_RGB565。
    int send_mode;
    // 图传发送上限帧率，0 表示不限速。
    uint32 send_max_fps;
    // 检测总开关：false 时关闭红色矩形检测链路。
    bool infer_enabled;
    // NCNN 子开关：false 时跳过 NCNN 推理，但保留红色矩形检测。
    bool ncnn_enabled;
    // 客户端发送开关：控制逐飞助手发送链路是否启用。
    bool client_sender_enabled;
    // ==================== 网页图传选型说明 ====================
    // 支持灰度/二值/彩图三路，格式可选 JPEG/PNG/BMP。
    // 传输效率优先时建议 JPEG；保真优先时建议 PNG。
    // UDP 网页图传开关：控制是否向电脑端发送视频帧。
    bool udp_web_enabled;
    // UDP 网页图传最大发送帧率，0 表示不限速。
    uint32 udp_web_max_fps;
    // UDP 网页图传是否发送灰度图。
    bool udp_web_send_gray_jpeg;
    // UDP 网页灰度图格式：0=JPEG，1=PNG，2=BMP。
    int udp_web_gray_image_format;
    // UDP 网页图传是否发送二值图。
    // 推荐默认关闭。二值图可由网页侧根据灰度图 + otsu_threshold 现算。
    bool udp_web_send_binary_jpeg;
    // UDP 网页二值图格式：0=JPEG，1=PNG，2=BMP。
    int udp_web_binary_image_format;
    // UDP 网页图传是否发送原始 BGR 彩图。
    bool udp_web_send_rgb_jpeg;
    // UDP 网页彩图格式：0=JPEG，1=PNG，2=BMP。
    int udp_web_rgb_image_format;
    // TCP 状态上报开关：控制是否向电脑端发送 JSON 状态数据。
    bool udp_web_tcp_enabled;
    // 电脑端接收服务 IP（运行 vision_pc_receiver.py 的主机地址）。
    const char *udp_web_server_ip;
    // 电脑端 UDP 视频端口（需与 PC 接收端 --udp-port 一致）。
    uint16 udp_web_video_port;
    // 电脑端 TCP 状态端口（需与 PC 接收端 --tcp-port 一致）。
    uint16 udp_web_meta_port;
    // 逐飞客户端 UDP 通道开关（与网页端 UDP/TCP 独立）。
    bool assistant_udp_enabled;
    // 逐飞客户端接收端 IP。
    const char *assistant_server_ip;
    // 逐飞客户端接收端端口。
    uint16 assistant_server_port;

    // ==================== 参数区域 1: 视觉处理 ====================
    // 包括迷宫法起点、去畸变、IPM 边界/中线后处理。
    // 采图模式：检测到红色矩形后，每 1s 保存一次推理 ROI 彩图。
    bool roi_capture_mode;
    // 去畸变开关：true=开启去畸变，false=关闭去畸变直通原图。
    bool undistort_enabled;

    // ==================== 参数区域 4: 网页状态扩展 ====================
    // 网页 CPU 占用率上报开关：true=在 TCP 状态 JSON 中附带 cpu_usage_percent。
    bool cpu_monitor_enabled;
} vision_runtime_config_t;

typedef struct
{
    // OTSU 二值化策略：true=按需 OTSU，false=先生成全图二值图。
    bool demand_otsu_enable;
    // 按需 OTSU 时是否保留完整二值图缓存。
    bool demand_otsu_keep_full_binary_cache;
} vision_processor_config_t;

// 视觉运行时配置：
// main.cpp 在启动时统一从这里读取并下发到各视觉模块。
extern const vision_runtime_config_t g_vision_runtime_config;

// 视觉处理器内部配置：
// vision_image_processor.cpp 在初始化和算法处理中统一从这里读取。
extern const vision_processor_config_t g_vision_processor_config;

#endif
