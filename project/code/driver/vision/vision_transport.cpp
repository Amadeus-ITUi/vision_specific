#include "driver/vision/vision_transport.h"

#include "driver/vision/vision_config.h"
#include "driver/vision/vision_infer_async.h"
#include "driver/vision/vision_image_processor.h"

#include "zf_driver_tcp_client.h"
#include "zf_driver_udp.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/opencv.hpp>

#include <arpa/inet.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace
{
// ---------- client sender ----------
static constexpr uint32 kClientDefaultMaxFps = 30;
static constexpr uint32 kClientMaxFpsUpper = 240;
// RGB565 临时缓存：仅在 VISION_SEND_RGB565 模式使用。
static std::vector<uint8> g_image_rgb565_frame(VISION_DOWNSAMPLED_WIDTH * VISION_DOWNSAMPLED_HEIGHT * 2);
// 客户端发送模式与开关。
static std::atomic<int> g_send_mode(VISION_SEND_BINARY);
static std::atomic<bool> g_send_enabled(true);
// 最近一次已配置模式（避免重复配置底层发送结构）。
static std::atomic<int> g_last_send_mode(-1);
// 最近一次客户端发送耗时（us）。
static std::atomic<uint32> g_last_send_time_us(0);
// 最近一次客户端发送时间戳（用于限频）。
static std::atomic<uint64> g_last_send_tick_us(0);
// 客户端发送最大 FPS（0 表示不限）。
static std::atomic<uint32> g_send_max_fps(kClientDefaultMaxFps);

// ---------- udp/tcp sender ----------
constexpr uint32 kUdpDefaultMaxFps = 30;
constexpr uint32 kUdpMaxFpsUpper = 120;
constexpr uint32 kMaxUdpPayload = 1200;
constexpr uint32 kUdpHeaderSize = 20;
constexpr uint32 kMagic = 0x56535544;
constexpr int kGrayJpegQuality = 100;
constexpr int kRgbJpegQuality = 80;
constexpr int kRoi64Size = 64;
constexpr int kRoiJpegQuality = 90;
constexpr int kIpmCanvasWidth = VISION_DOWNSAMPLED_WIDTH;
constexpr int kIpmCanvasHeight = VISION_DOWNSAMPLED_HEIGHT;

#pragma pack(push, 1)
struct udp_chunk_header_t
{
    uint32 magic;
    uint32 frame_id;
    uint16 chunk_idx;
    uint16 chunk_total;
    uint16 payload_len;
    uint16 width;
    uint16 height;
    uint8 mode;
    uint8 reserved;
};
#pragma pack(pop)

std::atomic<bool> g_udp_enabled(false);            // UDP 图像发送开关。
std::atomic<bool> g_tcp_enabled(true);             // TCP 状态发送开关。
std::atomic<uint32> g_udp_max_fps(kUdpDefaultMaxFps); // UDP 图像限频。
std::atomic<uint64> g_udp_last_send_tick_us(0);    // UDP 限频时间戳。
std::atomic<uint32> g_udp_frame_id(0);             // UDP 分片帧号。

std::mutex g_init_mutex;      // UDP/TCP 初始化锁。
bool g_udp_ready = false;     // UDP 初始化是否成功。
bool g_tcp_ready = false;     // TCP 初始化是否成功。
char g_server_ip[64] = {0};   // 接收端 IP。
uint16 g_video_port = 0;      // UDP 视频端口。
uint16 g_meta_port = 0;       // TCP 状态端口。

struct cpu_times_t
{
    uint64 idle = 0;
    uint64 total = 0;
};

std::mutex g_cpu_mutex;
bool g_cpu_has_last = false;
cpu_times_t g_cpu_last_times{};
bool g_cpu_has_value = false;
double g_cpu_last_percent = 0.0;
uint64 g_cpu_last_sample_tick_ms = 0;

static bool read_total_cpu_times(cpu_times_t *out)
{
    if (out == nullptr)
    {
        return false;
    }

    std::ifstream stat_file("/proc/stat");
    if (!stat_file.is_open())
    {
        return false;
    }

    std::string line;
    if (!std::getline(stat_file, line))
    {
        return false;
    }

    std::istringstream iss(line);
    std::string cpu_label;
    uint64 user = 0;
    uint64 nice = 0;
    uint64 system = 0;
    uint64 idle = 0;
    uint64 iowait = 0;
    uint64 irq = 0;
    uint64 softirq = 0;
    uint64 steal = 0;
    uint64 guest = 0;
    uint64 guest_nice = 0;
    if (!(iss >> cpu_label >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal >> guest >> guest_nice))
    {
        return false;
    }
    if (cpu_label != "cpu")
    {
        return false;
    }

    out->idle = idle + iowait;
    out->total = user + nice + system + idle + iowait + irq + softirq + steal + guest + guest_nice;
    return true;
}

static bool get_cached_cpu_usage_percent(double *out_percent)
{
    if (out_percent == nullptr)
    {
        return false;
    }

    const uint64 now_ms = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());

    std::lock_guard<std::mutex> lk(g_cpu_mutex);
    if ((now_ms - g_cpu_last_sample_tick_ms) >= 1000 || g_cpu_last_sample_tick_ms == 0)
    {
        cpu_times_t current{};
        if (read_total_cpu_times(&current))
        {
            if (g_cpu_has_last)
            {
                const uint64 delta_total = current.total - g_cpu_last_times.total;
                const uint64 delta_idle = current.idle - g_cpu_last_times.idle;
                if (delta_total > 0)
                {
                    g_cpu_last_percent = 100.0 * static_cast<double>(delta_total - delta_idle) / static_cast<double>(delta_total);
                    g_cpu_has_value = true;
                }
            }
            g_cpu_last_times = current;
            g_cpu_has_last = true;
            g_cpu_last_sample_tick_ms = now_ms;
        }
    }

    if (!g_cpu_has_value)
    {
        return false;
    }
    *out_percent = g_cpu_last_percent;
    return true;
}

static vision_web_image_format_enum sanitize_web_image_format(int format)
{
    switch (format)
    {
        case VISION_WEB_IMAGE_FORMAT_PNG:
            return VISION_WEB_IMAGE_FORMAT_PNG;
        case VISION_WEB_IMAGE_FORMAT_BMP:
            return VISION_WEB_IMAGE_FORMAT_BMP;
        default:
            return VISION_WEB_IMAGE_FORMAT_JPEG;
    }
}

static const char *opencv_ext_for_web_image_format(vision_web_image_format_enum format)
{
    switch (format)
    {
        case VISION_WEB_IMAGE_FORMAT_PNG:
            return ".png";
        case VISION_WEB_IMAGE_FORMAT_BMP:
            return ".bmp";
        default:
            return ".jpg";
    }
}

static vision_send_mode_enum vision_sender_sanitize_mode(vision_send_mode_enum mode)
{
    if (mode == VISION_SEND_BINARY)
    {
        return VISION_SEND_BINARY;
    }
    if (mode == VISION_SEND_RGB565)
    {
        return VISION_SEND_RGB565;
    }
    return VISION_SEND_GRAY;
}

// 作用：BGR 转 RGB565（大端）用于助手发送。
static void convert_bgr_to_rgb565_be(const uint8 *bgr_data, uint8 *rgb565_data, int width, int height)
{
    if (bgr_data == nullptr || rgb565_data == nullptr || width <= 0 || height <= 0)
    {
        return;
    }
    const int pixel_num = width * height;
    for (int i = 0; i < pixel_num; ++i)
    {
        uint8 b = bgr_data[i * 3 + 0];
        uint8 g = bgr_data[i * 3 + 1];
        uint8 r = bgr_data[i * 3 + 2];
        uint16 v = static_cast<uint16>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        rgb565_data[i * 2 + 0] = static_cast<uint8>(v >> 8);
        rgb565_data[i * 2 + 1] = static_cast<uint8>(v & 0xFF);
    }
}

// 作用：更新 RGB565 缓冲。
static void update_rgb565_from_bgr_source(const uint8 *bgr_data)
{
    if (bgr_data == nullptr)
    {
        std::memset(g_image_rgb565_frame.data(), 0, g_image_rgb565_frame.size());
        return;
    }
    convert_bgr_to_rgb565_be(bgr_data,
                             g_image_rgb565_frame.data(),
                             VISION_DOWNSAMPLED_WIDTH,
                             VISION_DOWNSAMPLED_HEIGHT);
}

static bool mode_enable_boundary_packet(vision_send_mode_enum mode)
{
    return mode == VISION_SEND_GRAY;
}

// 作用：首次配置助手图像发送与边线发送格式。
static void config_camera_send_packet(vision_send_mode_enum mode)
{
    uint16 *x1 = nullptr;
    uint16 *x2 = nullptr;
    uint16 *x3 = nullptr;
    uint16 *y1 = nullptr;
    uint16 *y2 = nullptr;
    uint16 *y3 = nullptr;
    uint16 dot_num = 0;
    vision_image_processor_get_boundaries(&x1, &x2, &x3, &y1, &y2, &y3, &dot_num);

    switch (mode)
    {
        case VISION_SEND_RGB565:
            seekfree_assistant_camera_information_config(SEEKFREE_ASSISTANT_RGB565,
                                                         g_image_rgb565_frame.data(),
                                                         VISION_DOWNSAMPLED_WIDTH,
                                                         VISION_DOWNSAMPLED_HEIGHT);
            break;
        case VISION_SEND_BINARY:
            seekfree_assistant_camera_information_config(SEEKFREE_ASSISTANT_GRAY,
                                                         const_cast<uint8 *>(vision_image_processor_binary_downsampled_u8_image()),
                                                         VISION_DOWNSAMPLED_WIDTH,
                                                         VISION_DOWNSAMPLED_HEIGHT);
            break;
        default:
            seekfree_assistant_camera_information_config(SEEKFREE_ASSISTANT_GRAY,
                                                         const_cast<uint8 *>(vision_image_processor_gray_downsampled_image()),
                                                         VISION_DOWNSAMPLED_WIDTH,
                                                         VISION_DOWNSAMPLED_HEIGHT);
            break;
    }

    if (mode_enable_boundary_packet(mode) && dot_num > 0 && x1 && x2 && x3 && y1 && y2 && y3)
    {
        seekfree_assistant_camera_boundary_config(XY_BOUNDARY, dot_num, x1, x2, x3, y1, y2, y3);
    }
    else
    {
        seekfree_assistant_camera_boundary_config(NO_BOUNDARY, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    g_last_send_mode.store(static_cast<int>(mode));
}

// 作用：刷新边线包（灰度模式下每帧刷新）。
static void refresh_camera_boundary_packet(vision_send_mode_enum mode)
{
    if (!mode_enable_boundary_packet(mode))
    {
        seekfree_assistant_camera_boundary_config(NO_BOUNDARY, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        return;
    }

    uint16 *x1 = nullptr;
    uint16 *x2 = nullptr;
    uint16 *x3 = nullptr;
    uint16 *y1 = nullptr;
    uint16 *y2 = nullptr;
    uint16 *y3 = nullptr;
    uint16 dot_num = 0;
    vision_image_processor_get_boundaries(&x1, &x2, &x3, &y1, &y2, &y3, &dot_num);
    if (dot_num > 0 && x1 && x2 && x3 && y1 && y2 && y3)
    {
        seekfree_assistant_camera_boundary_config(XY_BOUNDARY, dot_num, x1, x2, x3, y1, y2, y3);
    }
    else
    {
        seekfree_assistant_camera_boundary_config(NO_BOUNDARY, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    }
}

static uint64 now_us()
{
    return static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// 作用：UDP 限频抢占。
static bool try_acquire_udp_send_slot()
{
    const uint32 max_fps = g_udp_max_fps.load();
    if (max_fps == 0)
    {
        return true;
    }

    const uint64 now = now_us();
    const uint64 min_interval_us = 1000000ULL / static_cast<uint64>(max_fps);
    const uint64 last = g_udp_last_send_tick_us.load();
    if (last != 0 && (now - last) < min_interval_us)
    {
        return false;
    }
    g_udp_last_send_tick_us.store(now);
    return true;
}

// 作用：将灰度/二值图编码为指定格式（供 UDP 发送）。
static bool encode_gray_like_for_web(const uint8 *gray_u8,
                                     int width,
                                     int height,
                                     vision_web_image_format_enum format,
                                     int jpeg_quality,
                                     std::vector<uint8> *image_out)
{
    if (gray_u8 == nullptr || image_out == nullptr || width <= 0 || height <= 0)
    {
        return false;
    }
    cv::Mat img(height, width, CV_8UC1, const_cast<uint8 *>(gray_u8));
    std::vector<int> enc_params;
    if (format == VISION_WEB_IMAGE_FORMAT_JPEG)
    {
        // 本地计算页会基于该灰度帧重新跑同源算法，因此默认 JPEG 质量尽量高。
        enc_params = {cv::IMWRITE_JPEG_QUALITY, jpeg_quality};
    }
    return cv::imencode(opencv_ext_for_web_image_format(format), img, *image_out, enc_params);
}

static bool build_gray_image(std::vector<uint8> *image_out, int *width, int *height, uint8 *mode_out)
{
    if (image_out == nullptr || width == nullptr || height == nullptr || mode_out == nullptr)
    {
        return false;
    }
    const int w = VISION_DOWNSAMPLED_WIDTH;
    const int h = VISION_DOWNSAMPLED_HEIGHT;
    const uint8 *gray = vision_image_processor_gray_downsampled_image();
    const vision_web_image_format_enum format =
        sanitize_web_image_format(g_vision_runtime_config.udp_web_gray_image_format);
    if (!encode_gray_like_for_web(gray, w, h, format, kGrayJpegQuality, image_out))
    {
        return false;
    }
    *width = w;
    *height = h;
    *mode_out = 1;
    return true;
}

static bool build_binary_image(std::vector<uint8> *image_out, int *width, int *height, uint8 *mode_out)
{
    if (image_out == nullptr || width == nullptr || height == nullptr || mode_out == nullptr)
    {
        return false;
    }
    const int w = VISION_DOWNSAMPLED_WIDTH;
    const int h = VISION_DOWNSAMPLED_HEIGHT;
    const uint8 *binary = vision_image_processor_binary_downsampled_u8_image();
    const vision_web_image_format_enum format =
        sanitize_web_image_format(g_vision_runtime_config.udp_web_binary_image_format);
    if (!encode_gray_like_for_web(binary, w, h, format, kGrayJpegQuality, image_out))
    {
        return false;
    }
    *width = w;
    *height = h;
    *mode_out = 0;
    return true;
}

static bool build_rgb_image(std::vector<uint8> *image_out, int *width, int *height, uint8 *mode_out)
{
    if (image_out == nullptr || width == nullptr || height == nullptr || mode_out == nullptr)
    {
        return false;
    }
    const int w = UVC_WIDTH;
    const int h = UVC_HEIGHT;
    const uint8 *bgr = vision_image_processor_bgr_full_image();
    if (bgr == nullptr)
    {
        return false;
    }
    cv::Mat img(h, w, CV_8UC3, const_cast<uint8 *>(bgr));
    const vision_web_image_format_enum format =
        sanitize_web_image_format(g_vision_runtime_config.udp_web_rgb_image_format);
    std::vector<int> enc_params;
    if (format == VISION_WEB_IMAGE_FORMAT_JPEG)
    {
        enc_params = {cv::IMWRITE_JPEG_QUALITY, kRgbJpegQuality};
    }
    if (!cv::imencode(opencv_ext_for_web_image_format(format), img, *image_out, enc_params))
    {
        return false;
    }
    *width = w;
    *height = h;
    *mode_out = 2;
    return true;
}

static bool map_proc_roi_to_full_rect(int proc_x,
                                      int proc_y,
                                      int proc_w,
                                      int proc_h,
                                      int *full_x,
                                      int *full_y,
                                      int *full_w,
                                      int *full_h)
{
    if (full_x == nullptr || full_y == nullptr || full_w == nullptr || full_h == nullptr)
    {
        return false;
    }
    if (proc_w <= 0 || proc_h <= 0)
    {
        return false;
    }

    const int proc_base_w = VISION_DOWNSAMPLED_WIDTH;
    const int proc_base_h = VISION_DOWNSAMPLED_HEIGHT;
    if (proc_base_w <= 0 || proc_base_h <= 0)
    {
        return false;
    }

    const auto clampi = [](int v, int lo, int hi) -> int
    {
        if (v < lo)
        {
            return lo;
        }
        if (v > hi)
        {
            return hi;
        }
        return v;
    };

    const int x0_proc = clampi(proc_x, 0, proc_base_w);
    const int y0_proc = clampi(proc_y, 0, proc_base_h);
    const int x1_proc = clampi(proc_x + proc_w, 0, proc_base_w);
    const int y1_proc = clampi(proc_y + proc_h, 0, proc_base_h);
    if (x1_proc <= x0_proc || y1_proc <= y0_proc)
    {
        return false;
    }

    int x0_full = static_cast<int>((static_cast<int64_t>(x0_proc) * UVC_WIDTH) / proc_base_w);
    int y0_full = static_cast<int>((static_cast<int64_t>(y0_proc) * UVC_HEIGHT) / proc_base_h);
    int x1_full = static_cast<int>((static_cast<int64_t>(x1_proc) * UVC_WIDTH + proc_base_w - 1) / proc_base_w);
    int y1_full = static_cast<int>((static_cast<int64_t>(y1_proc) * UVC_HEIGHT + proc_base_h - 1) / proc_base_h);

    x0_full = clampi(x0_full, 0, UVC_WIDTH - 1);
    y0_full = clampi(y0_full, 0, UVC_HEIGHT - 1);
    x1_full = clampi(x1_full, 1, UVC_WIDTH);
    y1_full = clampi(y1_full, 1, UVC_HEIGHT);
    if (x1_full <= x0_full || y1_full <= y0_full)
    {
        return false;
    }

    *full_x = x0_full;
    *full_y = y0_full;
    *full_w = x1_full - x0_full;
    *full_h = y1_full - y0_full;
    return true;
}

static bool build_roi64_image(std::vector<uint8> *image_out, int *width, int *height, uint8 *mode_out)
{
    if (image_out == nullptr || width == nullptr || height == nullptr || mode_out == nullptr)
    {
        return false;
    }

    bool roi_valid = false;
    int roi_x = 0;
    int roi_y = 0;
    int roi_w = 0;
    int roi_h = 0;
    vision_image_processor_get_ncnn_roi(&roi_valid, &roi_x, &roi_y, &roi_w, &roi_h);
    if (!roi_valid)
    {
        return false;
    }

    int full_x = 0;
    int full_y = 0;
    int full_w = 0;
    int full_h = 0;
    if (!map_proc_roi_to_full_rect(roi_x, roi_y, roi_w, roi_h, &full_x, &full_y, &full_w, &full_h))
    {
        return false;
    }

    const uint8 *bgr = vision_image_processor_bgr_full_image();
    if (bgr == nullptr)
    {
        return false;
    }

    cv::Mat full(UVC_HEIGHT, UVC_WIDTH, CV_8UC3, const_cast<uint8 *>(bgr));
    const cv::Rect roi_rect(full_x, full_y, full_w, full_h);
    cv::Mat roi = full(roi_rect);
    cv::Mat roi64;
    cv::resize(roi, roi64, cv::Size(kRoi64Size, kRoi64Size), 0.0, 0.0, cv::INTER_LINEAR);

    const vision_web_image_format_enum format =
        sanitize_web_image_format(g_vision_runtime_config.udp_web_rgb_image_format);
    std::vector<int> enc_params;
    if (format == VISION_WEB_IMAGE_FORMAT_JPEG)
    {
        enc_params = {cv::IMWRITE_JPEG_QUALITY, kRoiJpegQuality};
    }
    if (!cv::imencode(opencv_ext_for_web_image_format(format), roi64, *image_out, enc_params))
    {
        return false;
    }

    *width = kRoi64Size;
    *height = kRoi64Size;
    *mode_out = 3;
    return true;
}

// 作用：发送 UDP 分片帧。
static void send_udp_frame(const std::vector<uint8> &image_bytes,
                           int width,
                           int height,
                           uint8 mode,
                           vision_web_image_format_enum format)
{
    if (!g_udp_ready || image_bytes.empty())
    {
        return;
    }

    const uint32 frame_id = g_udp_frame_id.fetch_add(1);
    const uint32 max_chunk_data = kMaxUdpPayload - kUdpHeaderSize;
    const uint32 chunk_total = (static_cast<uint32>(image_bytes.size()) + max_chunk_data - 1U) / max_chunk_data;
    std::vector<uint8> packet;
    packet.resize(kMaxUdpPayload);

    for (uint32 i = 0; i < chunk_total; ++i)
    {
        const uint32 offset = i * max_chunk_data;
        const uint32 remain = static_cast<uint32>(image_bytes.size()) - offset;
        const uint32 payload_len = (remain > max_chunk_data) ? max_chunk_data : remain;

        udp_chunk_header_t hdr{};
        hdr.magic = htonl(kMagic);
        hdr.frame_id = htonl(frame_id);
        hdr.chunk_idx = htons(static_cast<uint16>(i));
        hdr.chunk_total = htons(static_cast<uint16>(chunk_total));
        hdr.payload_len = htons(static_cast<uint16>(payload_len));
        hdr.width = htons(static_cast<uint16>(width));
        hdr.height = htons(static_cast<uint16>(height));
        hdr.mode = mode;
        hdr.reserved = static_cast<uint8>(format);

        std::memcpy(packet.data(), &hdr, sizeof(hdr));
        std::memcpy(packet.data() + sizeof(hdr), image_bytes.data() + offset, payload_len);
        udp_send_data(packet.data(), payload_len + sizeof(hdr));
    }
}

// 作用：发送 TCP JSON 状态（精简版：采图/检测/推理验证所需字段）。
static void send_tcp_status()
{
    if (!g_tcp_enabled.load() || !g_tcp_ready)
    {
        return;
    }

    uint32 capture_wait_us = 0;
    uint32 preprocess_us = 0;
    uint32 otsu_us = 0;
    uint32 postprocess_us = 0;
    uint32 total_us = 0;
    vision_image_processor_get_last_perf_us(&capture_wait_us, &preprocess_us, &otsu_us, &postprocess_us, &total_us);
    const uint8 otsu_threshold = vision_image_processor_get_last_otsu_threshold();
    bool red_found = false;
    int red_x = 0;
    int red_y = 0;
    int red_w = 0;
    int red_h = 0;
    int red_cx = 0;
    int red_cy = 0;
    vision_image_processor_get_red_rect(&red_found, &red_x, &red_y, &red_w, &red_h, &red_cx, &red_cy);

    bool roi_valid = false;
    int roi_x = 0;
    int roi_y = 0;
    int roi_w = 0;
    int roi_h = 0;
    vision_image_processor_get_ncnn_roi(&roi_valid, &roi_x, &roi_y, &roi_w, &roi_h);

    vision_infer_async_result_t infer_result{};
    const bool has_infer_result = vision_infer_async_fetch_latest(&infer_result);
    const bool infer_enabled = vision_infer_async_enabled();

    const int64_t ts_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now().time_since_epoch())
                              .count();

    std::string line;
    line.reserve(1024);
    line += "{";
    line += "\"ts_ms\":" + std::to_string(ts_ms);
    line += ",\"otsu_threshold\":" + std::to_string(static_cast<int>(otsu_threshold));
    line += ",\"capture_wait_us\":" + std::to_string(capture_wait_us);
    line += ",\"preprocess_us\":" + std::to_string(preprocess_us);
    line += ",\"otsu_us\":" + std::to_string(otsu_us);
    line += ",\"postprocess_us\":" + std::to_string(postprocess_us);
    line += ",\"total_us\":" + std::to_string(total_us);
    line += ",\"red_found\":" + std::string(red_found ? "1" : "0");
    line += ",\"red_x\":" + std::to_string(red_x);
    line += ",\"red_y\":" + std::to_string(red_y);
    line += ",\"red_w\":" + std::to_string(red_w);
    line += ",\"red_h\":" + std::to_string(red_h);
    line += ",\"red_cx\":" + std::to_string(red_cx);
    line += ",\"red_cy\":" + std::to_string(red_cy);
    line += ",\"red_area\":" + std::to_string(vision_image_processor_get_red_rect_area());
    line += ",\"red_pixel_count\":" + std::to_string(vision_image_processor_get_red_rect_area());
    line += ",\"red\":[" + std::to_string(red_x) + "," + std::to_string(red_y) + "," +
            std::to_string(red_w) + "," + std::to_string(red_h) + "," +
            std::to_string(red_cx) + "," + std::to_string(red_cy) + "]";
    line += ",\"roi_valid\":" + std::string(roi_valid ? "1" : "0");
    line += ",\"roi\":[" + std::to_string(roi_x) + "," + std::to_string(roi_y) + "," +
            std::to_string(roi_w) + "," + std::to_string(roi_h) + "]";
    line += ",\"infer_enabled\":" + std::string(infer_enabled ? "1" : "0");
    line += ",\"ncnn_has_result\":" + std::string(has_infer_result ? "1" : "0");
    line += ",\"ncnn_infer_valid\":" + std::string((has_infer_result && infer_result.ncnn_infer_valid) ? "1" : "0");
    line += ",\"ncnn_infer_us\":" + std::to_string(has_infer_result ? infer_result.ncnn_infer_us : 0);
    line += ",\"ncnn_top_class_id\":" + std::to_string(has_infer_result ? infer_result.ncnn_top_class_id : -1);
    line += ",\"ncnn_top_score\":" + std::to_string(has_infer_result ? infer_result.ncnn_top_score : 0.0f);
    line += ",\"ncnn_top_label\":\"" + std::string((has_infer_result && infer_result.ncnn_infer_valid) ? infer_result.ncnn_top_label : "") + "\"";

    line += ",\"ncnn_probs\":[";
    if (has_infer_result && infer_result.ncnn_infer_valid)
    {
        for (int i = 0; i < infer_result.ncnn_class_count; ++i)
        {
            if (i > 0)
            {
                line += ",";
            }
            line += "[\"" + std::string(infer_result.ncnn_labels[i]) + "\"," + std::to_string(infer_result.ncnn_probs[i]) + "]";
        }
    }
    line += "]";
    line += ",\"gray_size\":[" + std::to_string(VISION_DOWNSAMPLED_WIDTH) + "," +
            std::to_string(VISION_DOWNSAMPLED_HEIGHT) + "]";
    line += ",\"ipm_size\":[" + std::to_string(kIpmCanvasWidth) + "," +
            std::to_string(kIpmCanvasHeight) + "]";
    line += ",\"udp_web_max_fps\":" + std::to_string(g_vision_runtime_config.udp_web_max_fps);
    line += ",\"udp_web_send_gray\":" + std::string(g_vision_runtime_config.udp_web_send_gray_jpeg ? "1" : "0");
    line += ",\"udp_web_send_binary\":" + std::string(g_vision_runtime_config.udp_web_send_binary_jpeg ? "1" : "0");
    line += ",\"udp_web_send_rgb\":" + std::string(g_vision_runtime_config.udp_web_send_rgb_jpeg ? "1" : "0");
    line += ",\"udp_web_send_roi64\":" + std::string(roi_valid ? "1" : "0");
    line += ",\"udp_web_gray_image_format\":" + std::to_string(
        static_cast<int>(sanitize_web_image_format(g_vision_runtime_config.udp_web_gray_image_format)));
    line += ",\"udp_web_binary_image_format\":" + std::to_string(
        static_cast<int>(sanitize_web_image_format(g_vision_runtime_config.udp_web_binary_image_format)));
    line += ",\"udp_web_rgb_image_format\":" + std::to_string(
        static_cast<int>(sanitize_web_image_format(g_vision_runtime_config.udp_web_rgb_image_format)));
    line += ",\"camera_capture_width\":" + std::to_string(UVC_WIDTH);
    line += ",\"camera_capture_height\":" + std::to_string(UVC_HEIGHT);
    line += ",\"camera_capture_fps\":" + std::to_string(g_vision_runtime_config.camera_capture_fps);
    line += ",\"roi64_size\":[" + std::to_string(kRoi64Size) + "," + std::to_string(kRoi64Size) + "]";
    line += ",\"cpu_monitor_enabled\":" + std::string(g_vision_runtime_config.cpu_monitor_enabled ? "1" : "0");

    if (g_vision_runtime_config.cpu_monitor_enabled)
    {
        double cpu_usage_percent = 0.0;
        if (get_cached_cpu_usage_percent(&cpu_usage_percent))
        {
            line += ",\"cpu_usage_percent\":" + std::to_string(cpu_usage_percent);
        }
        else
        {
            line += ",\"cpu_usage_percent\":null";
        }
    }
    else
    {
        line += ",\"cpu_usage_percent\":null";
    }
    line += "}";
    line += "\n";

    tcp_client_send_data(reinterpret_cast<const uint8 *>(line.data()), static_cast<uint32>(line.size()));
}

} // namespace

void vision_transport_init()
{
    // 首帧前不做底层图像包配置，避免空指针或黑屏。
    g_last_send_mode.store(-1);
}

void vision_transport_send_step()
{
    // 发送统一入口：先客户端发送，再 UDP/TCP 发送。
    auto t0 = std::chrono::steady_clock::now();
    bool allow_send = true;
    const uint32 max_fps = g_send_max_fps.load();
    if (max_fps > 0)
    {
        const uint64 now_us = static_cast<uint64>(
            std::chrono::duration_cast<std::chrono::microseconds>(t0.time_since_epoch()).count());
        const uint64 min_interval_us = 1000000ULL / static_cast<uint64>(max_fps);
        const uint64 last_us = g_last_send_tick_us.load();
        if (last_us != 0 && (now_us - last_us) < min_interval_us)
        {
            allow_send = false;
        }
    }

    if (!allow_send || !g_send_enabled.load())
    {
        g_last_send_time_us.store(0);
    }
    else
    {
        vision_send_mode_enum mode = vision_sender_sanitize_mode(
            static_cast<vision_send_mode_enum>(g_send_mode.load()));
        if (g_last_send_mode.load() != static_cast<int>(mode))
        {
            config_camera_send_packet(mode);
        }
        refresh_camera_boundary_packet(mode);
        if (mode == VISION_SEND_RGB565)
        {
            update_rgb565_from_bgr_source(vision_image_processor_bgr_downsampled_image());
        }
        seekfree_assistant_camera_send();
        auto t1 = std::chrono::steady_clock::now();
        g_last_send_tick_us.store(static_cast<uint64>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1.time_since_epoch()).count()));
        g_last_send_time_us.store(static_cast<uint32>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count()));
    }

    if (try_acquire_udp_send_slot())
    {
        if (g_udp_enabled.load() && g_vision_runtime_config.udp_web_send_gray_jpeg)
        {
            std::vector<uint8> gray_image;
            int width = 0;
            int height = 0;
            uint8 mode = 0;
            const vision_web_image_format_enum format =
                sanitize_web_image_format(g_vision_runtime_config.udp_web_gray_image_format);
            if (build_gray_image(&gray_image, &width, &height, &mode))
            {
                send_udp_frame(gray_image, width, height, mode, format);
            }
        }
        if (g_udp_enabled.load() && g_vision_runtime_config.udp_web_send_binary_jpeg)
        {
            std::vector<uint8> binary_image;
            int width = 0;
            int height = 0;
            uint8 mode = 0;
            const vision_web_image_format_enum format =
                sanitize_web_image_format(g_vision_runtime_config.udp_web_binary_image_format);
            if (build_binary_image(&binary_image, &width, &height, &mode))
            {
                send_udp_frame(binary_image, width, height, mode, format);
            }
        }
        if (g_udp_enabled.load() && g_vision_runtime_config.udp_web_send_rgb_jpeg)
        {
            std::vector<uint8> rgb_image;
            int width = 0;
            int height = 0;
            uint8 mode = 0;
            const vision_web_image_format_enum format =
                sanitize_web_image_format(g_vision_runtime_config.udp_web_rgb_image_format);
            if (build_rgb_image(&rgb_image, &width, &height, &mode))
            {
                send_udp_frame(rgb_image, width, height, mode, format);
            }
        }
        if (g_udp_enabled.load())
        {
            std::vector<uint8> roi64_image;
            int width = 0;
            int height = 0;
            uint8 mode = 0;
            const vision_web_image_format_enum format =
                sanitize_web_image_format(g_vision_runtime_config.udp_web_rgb_image_format);
            if (build_roi64_image(&roi64_image, &width, &height, &mode))
            {
                send_udp_frame(roi64_image, width, height, mode, format);
            }
        }
        send_tcp_status();
    }
}

uint32 vision_transport_get_last_send_time_us()
{
    return g_last_send_time_us.load();
}

void vision_transport_set_send_mode(vision_send_mode_enum mode)
{
    g_send_mode.store(static_cast<int>(vision_sender_sanitize_mode(mode)));
}

vision_send_mode_enum vision_transport_get_send_mode()
{
    return static_cast<vision_send_mode_enum>(g_send_mode.load());
}

void vision_transport_set_send_max_fps(uint32 max_fps)
{
    uint32 v = max_fps;
    if (v > kClientMaxFpsUpper)
    {
        v = kClientMaxFpsUpper;
    }
    g_send_max_fps.store(v);
    g_last_send_tick_us.store(0);
}

uint32 vision_transport_get_send_max_fps()
{
    return g_send_max_fps.load();
}

void vision_transport_set_send_enabled(bool enabled)
{
    g_send_enabled.store(enabled);
}

bool vision_transport_is_send_enabled()
{
    return g_send_enabled.load();
}

bool vision_transport_udp_init(const char *server_ip, uint16 video_port, uint16 meta_port)
{
    // 参数意义：
    // - server_ip: PC 接收端 IP；
    // - video_port: UDP 视频端口；
    // - meta_port: TCP 状态端口（可为 0）。
    std::lock_guard<std::mutex> lk(g_init_mutex);
    if (server_ip == nullptr || server_ip[0] == '\0' || video_port == 0)
    {
        return false;
    }
    std::snprintf(g_server_ip, sizeof(g_server_ip), "%s", server_ip);
    g_video_port = video_port;
    g_meta_port = meta_port;

    g_udp_ready = (udp_init(g_server_ip, g_video_port) == 0);
    g_tcp_ready = false;
    if (g_meta_port > 0)
    {
        g_tcp_ready = (tcp_client_init(g_server_ip, g_meta_port) == 0);
        if (!g_tcp_ready)
        {
            g_tcp_ready = true;
        }
    }

    g_udp_last_send_tick_us.store(0);
    return g_udp_ready;
}

void vision_transport_udp_cleanup()
{
}

void vision_transport_udp_set_enabled(bool enabled)
{
    g_udp_enabled.store(enabled);
}

bool vision_transport_udp_is_enabled()
{
    return g_udp_enabled.load();
}

void vision_transport_udp_set_max_fps(uint32 max_fps)
{
    uint32 v = max_fps;
    if (v > kUdpMaxFpsUpper)
    {
        v = kUdpMaxFpsUpper;
    }
    g_udp_max_fps.store(v);
    g_udp_last_send_tick_us.store(0);
}

uint32 vision_transport_udp_get_max_fps()
{
    return g_udp_max_fps.load();
}

void vision_transport_udp_set_tcp_enabled(bool enabled)
{
    g_tcp_enabled.store(enabled);
}

bool vision_transport_udp_tcp_enabled()
{
    return g_tcp_enabled.load();
}
