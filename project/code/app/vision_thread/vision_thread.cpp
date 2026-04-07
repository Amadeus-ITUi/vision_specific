#include "vision_thread.h"

#include "driver/vision/vision_pipeline.h"

#include <atomic>
#include <thread>

namespace
{
std::thread g_vision_thread;
std::atomic<bool> g_vision_running(false);

static vision_thread_send_mode_enum vision_thread_sanitize_send_mode(vision_thread_send_mode_enum mode)
{
    if (mode == VISION_THREAD_SEND_BINARY)
    {
        return VISION_THREAD_SEND_BINARY;
    }
    if (mode == VISION_THREAD_SEND_RGB565)
    {
        return VISION_THREAD_SEND_RGB565;
    }
    return VISION_THREAD_SEND_GRAY;
}

void vision_loop()
{
    while (g_vision_running.load())
    {
        if (!vision_pipeline_process_step())
        {
            system_delay_ms(5);
            continue;
        }

        vision_pipeline_send_step();
    }
}
} // namespace

bool vision_thread_init(const char *camera_path, LQ_NCNN *ncnn, bool ncnn_ready)
{
    if (g_vision_running.load())
    {
        return true;
    }

    if (!vision_pipeline_init(camera_path, ncnn, ncnn_ready))
    {
        return false;
    }

    g_vision_running = true;
    g_vision_thread = std::thread(vision_loop);
    return true;
}

bool vision_thread_init(const char *camera_path)
{
    return vision_thread_init(camera_path, nullptr, false);
}

void vision_thread_cleanup()
{
    g_vision_running = false;

    if (g_vision_thread.joinable())
    {
        g_vision_thread.join();
    }

    vision_pipeline_cleanup();
}

bool vision_thread_is_running()
{
    return g_vision_running.load();
}

void vision_thread_set_send_mode(vision_thread_send_mode_enum mode)
{
    const vision_thread_send_mode_enum mode_sanitized = vision_thread_sanitize_send_mode(mode);
    vision_pipeline_set_send_mode(static_cast<vision_send_mode_enum>(mode_sanitized));
}

vision_thread_send_mode_enum vision_thread_get_send_mode()
{
    return static_cast<vision_thread_send_mode_enum>(vision_pipeline_get_send_mode());
}

void vision_thread_set_send_max_fps(uint32 max_fps)
{
    vision_pipeline_set_send_max_fps(max_fps);
}

uint32 vision_thread_get_send_max_fps()
{
    return vision_pipeline_get_send_max_fps();
}

void vision_thread_set_client_sender_enabled(bool enabled)
{
    vision_pipeline_set_send_enabled(enabled);
}

bool vision_thread_client_sender_enabled()
{
    return vision_pipeline_is_send_enabled();
}

void vision_thread_set_infer_enabled(bool enabled)
{
    vision_pipeline_set_infer_enabled(enabled);
}

bool vision_thread_infer_enabled()
{
    return vision_pipeline_infer_enabled();
}

void vision_thread_set_ncnn_enabled(bool enabled)
{
    vision_pipeline_set_ncnn_enabled(enabled);
}

bool vision_thread_ncnn_enabled()
{
    return vision_pipeline_ncnn_enabled();
}

void vision_thread_set_roi_capture_mode(bool enabled)
{
    vision_pipeline_set_roi_capture_mode(enabled);
}

bool vision_thread_roi_capture_mode_enabled()
{
    return vision_pipeline_roi_capture_mode_enabled();
}
