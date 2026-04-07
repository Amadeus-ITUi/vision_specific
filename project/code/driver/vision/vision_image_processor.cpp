#include "driver/vision/vision_image_processor.h"
#include "driver/vision/vision_config.h"
#include "driver/vision/vision_frame_capture.h"

#include <opencv2/opencv.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

namespace
{
static constexpr int kProcWidth = VISION_DOWNSAMPLED_WIDTH;
static constexpr int kProcHeight = VISION_DOWNSAMPLED_HEIGHT;
static constexpr int kBoundaryNum = VISION_DOWNSAMPLED_HEIGHT * 2;

static uint8 g_image_bgr_full[UVC_HEIGHT * UVC_WIDTH * 3] = {0};
static uint8 g_image_bgr[kProcHeight * kProcWidth * 3] = {0};
static uint8 g_image_gray[kProcHeight * kProcWidth] = {0};
static uint8 g_image_binary[kProcHeight * kProcWidth] = {0};
static uint8 g_image_rgb565[kProcHeight * kProcWidth * 2] = {0};

static uint16 g_x1[kBoundaryNum] = {0};
static uint16 g_x2[kBoundaryNum] = {0};
static uint16 g_x3[kBoundaryNum] = {0};
static uint16 g_y1[kBoundaryNum] = {0};
static uint16 g_y2[kBoundaryNum] = {0};
static uint16 g_y3[kBoundaryNum] = {0};
static uint16 g_dot_num = 0;

static uint32 g_last_capture_wait_us = 0;
static uint32 g_last_preprocess_us = 0;
static uint32 g_last_otsu_us = 0;
static uint32 g_last_postprocess_us = 0;
static uint32 g_last_total_us = 0;
static uint32 g_last_red_detect_us = 0;
static uint8 g_last_otsu_threshold = 127;

static std::atomic<bool> g_undistort_enabled(g_vision_runtime_config.undistort_enabled);

static bool g_red_rect_found = false;
static int g_red_rect_x = 0;
static int g_red_rect_y = 0;
static int g_red_rect_w = 0;
static int g_red_rect_h = 0;
static int g_red_rect_cx = 0;
static int g_red_rect_cy = 0;
static int g_red_rect_area = 0;

static bool g_ncnn_roi_valid = false;
static int g_ncnn_roi_x = 0;
static int g_ncnn_roi_y = 0;
static int g_ncnn_roi_w = 0;
static int g_ncnn_roi_h = 0;

static std::mutex g_detect_mutex;

static void clear_boundaries()
{
    std::fill_n(g_x1, kBoundaryNum, static_cast<uint16>(0));
    std::fill_n(g_x2, kBoundaryNum, static_cast<uint16>(0));
    std::fill_n(g_x3, kBoundaryNum, static_cast<uint16>(0));
    std::fill_n(g_y1, kBoundaryNum, static_cast<uint16>(0));
    std::fill_n(g_y2, kBoundaryNum, static_cast<uint16>(0));
    std::fill_n(g_y3, kBoundaryNum, static_cast<uint16>(0));
    g_dot_num = 0;
}

static void set_rgb565_from_bgr(const cv::Mat &bgr)
{
    for (int y = 0; y < kProcHeight; ++y)
    {
        const cv::Vec3b *row = bgr.ptr<cv::Vec3b>(y);
        for (int x = 0; x < kProcWidth; ++x)
        {
            const uint8 bb = row[x][0];
            const uint8 gg = row[x][1];
            const uint8 rr = row[x][2];
            const uint16 rgb565 = static_cast<uint16>(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
            const int idx = (y * kProcWidth + x) * 2;
            g_image_rgb565[idx] = static_cast<uint8>(rgb565 >> 8);
            g_image_rgb565[idx + 1] = static_cast<uint8>(rgb565 & 0xFF);
        }
    }
}

} // namespace

bool vision_image_processor_init(const char *camera_path)
{
    if (!vision_frame_capture_init(camera_path))
    {
        return false;
    }
    clear_boundaries();
    g_last_otsu_threshold = 127;
    return true;
}

void vision_image_processor_cleanup()
{
    vision_frame_capture_cleanup();
}

bool vision_image_processor_process_step()
{
    const auto t0 = std::chrono::steady_clock::now();
    if (!vision_frame_capture_wait_next_bgr(g_image_bgr_full, sizeof(g_image_bgr_full), 100, &g_last_capture_wait_us))
    {
        g_last_preprocess_us = 0;
        g_last_otsu_us = 0;
        g_last_postprocess_us = 0;
        g_last_total_us = g_last_capture_wait_us;
        return false;
    }

    const auto t_pre_start = std::chrono::steady_clock::now();
    cv::Mat full(UVC_HEIGHT, UVC_WIDTH, CV_8UC3, g_image_bgr_full);
    cv::Mat proc(kProcHeight, kProcWidth, CV_8UC3, g_image_bgr);

    if (UVC_WIDTH == kProcWidth && UVC_HEIGHT == kProcHeight)
    {
        std::memcpy(g_image_bgr, g_image_bgr_full, sizeof(g_image_bgr));
    }
    else
    {
        cv::resize(full, proc, cv::Size(kProcWidth, kProcHeight), 0.0, 0.0, cv::INTER_LINEAR);
    }

    cv::Mat gray(kProcHeight, kProcWidth, CV_8UC1, g_image_gray);
    cv::cvtColor(proc, gray, cv::COLOR_BGR2GRAY);
    set_rgb565_from_bgr(proc);
    const auto t_pre_end = std::chrono::steady_clock::now();

    const auto t_otsu_start = t_pre_end;
    cv::Mat binary(kProcHeight, kProcWidth, CV_8UC1, g_image_binary);
    const double otsu = cv::threshold(gray, binary, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
    g_last_otsu_threshold = static_cast<uint8>(std::clamp(static_cast<int>(std::lround(otsu)), 0, 255));
    const auto t_otsu_end = std::chrono::steady_clock::now();

    clear_boundaries();

    const auto t_end = std::chrono::steady_clock::now();
    g_last_preprocess_us = static_cast<uint32>(
        std::chrono::duration_cast<std::chrono::microseconds>(t_pre_end - t_pre_start).count());
    g_last_otsu_us = static_cast<uint32>(
        std::chrono::duration_cast<std::chrono::microseconds>(t_otsu_end - t_otsu_start).count());
    g_last_postprocess_us = static_cast<uint32>(
        std::chrono::duration_cast<std::chrono::microseconds>(t_end - t_otsu_end).count());
    g_last_total_us = static_cast<uint32>(
        std::chrono::duration_cast<std::chrono::microseconds>(t_end - t0).count());

    return true;
}

void vision_image_processor_set_undistort_enabled(bool enabled)
{
    g_undistort_enabled.store(enabled);
}

bool vision_image_processor_undistort_enabled()
{
    return g_undistort_enabled.load();
}

void vision_image_processor_get_last_perf_us(uint32 *capture_wait_us,
                                             uint32 *preprocess_us,
                                             uint32 *otsu_us,
                                             uint32 *postprocess_us,
                                             uint32 *total_us)
{
    if (capture_wait_us)
    {
        *capture_wait_us = g_last_capture_wait_us;
    }
    if (preprocess_us)
    {
        *preprocess_us = g_last_preprocess_us;
    }
    if (otsu_us)
    {
        *otsu_us = g_last_otsu_us;
    }
    if (postprocess_us)
    {
        *postprocess_us = g_last_postprocess_us;
    }
    if (total_us)
    {
        *total_us = g_last_total_us;
    }
}

uint8 vision_image_processor_get_last_otsu_threshold() { return g_last_otsu_threshold; }

void vision_image_processor_get_last_red_detect_us(uint32 *red_detect_us)
{
    if (red_detect_us)
    {
        std::lock_guard<std::mutex> lk(g_detect_mutex);
        *red_detect_us = g_last_red_detect_us;
    }
}

const uint8 *vision_image_processor_gray_image() { return g_image_gray; }
const uint8 *vision_image_processor_binary_u8_image() { return g_image_binary; }
const uint8 *vision_image_processor_bgr_image() { return g_image_bgr; }
const uint8 *vision_image_processor_bgr_full_image() { return g_image_bgr_full; }
const uint8 *vision_image_processor_rgb565_image() { return g_image_rgb565; }

const uint8 *vision_image_processor_gray_downsampled_image() { return g_image_gray; }
const uint8 *vision_image_processor_binary_downsampled_u8_image() { return g_image_binary; }
const uint8 *vision_image_processor_bgr_downsampled_image() { return g_image_bgr; }
const uint8 *vision_image_processor_rgb565_downsampled_image() { return g_image_rgb565; }

void vision_image_processor_get_boundaries(uint16 **x1, uint16 **x2, uint16 **x3,
                                           uint16 **y1, uint16 **y2, uint16 **y3,
                                           uint16 *dot_num)
{
    if (x1) *x1 = g_x1;
    if (x2) *x2 = g_x2;
    if (x3) *x3 = g_x3;
    if (y1) *y1 = g_y1;
    if (y2) *y2 = g_y2;
    if (y3) *y3 = g_y3;
    if (dot_num) *dot_num = g_dot_num;
}

void vision_image_processor_get_red_rect(bool *found, int *x, int *y, int *w, int *h, int *cx, int *cy)
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    if (found) *found = g_red_rect_found;
    if (x) *x = g_red_rect_x;
    if (y) *y = g_red_rect_y;
    if (w) *w = g_red_rect_w;
    if (h) *h = g_red_rect_h;
    if (cx) *cx = g_red_rect_cx;
    if (cy) *cy = g_red_rect_cy;
}

int vision_image_processor_get_red_rect_area()
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    return g_red_rect_area;
}

void vision_image_processor_set_red_rect(bool found, int x, int y, int w, int h, int cx, int cy, int area)
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    g_red_rect_found = found;
    g_red_rect_x = x;
    g_red_rect_y = y;
    g_red_rect_w = w;
    g_red_rect_h = h;
    g_red_rect_cx = cx;
    g_red_rect_cy = cy;
    g_red_rect_area = area;
}

void vision_image_processor_set_last_red_detect_us(uint32 red_detect_us)
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    g_last_red_detect_us = red_detect_us;
}

void vision_image_processor_set_ncnn_roi(bool valid, int x, int y, int w, int h)
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    g_ncnn_roi_valid = valid;
    g_ncnn_roi_x = x;
    g_ncnn_roi_y = y;
    g_ncnn_roi_w = w;
    g_ncnn_roi_h = h;
}

void vision_image_processor_get_ncnn_roi(bool *valid, int *x, int *y, int *w, int *h)
{
    std::lock_guard<std::mutex> lk(g_detect_mutex);
    if (valid) *valid = g_ncnn_roi_valid;
    if (x) *x = g_ncnn_roi_x;
    if (y) *y = g_ncnn_roi_y;
    if (w) *w = g_ncnn_roi_w;
    if (h) *h = g_ncnn_roi_h;
}
