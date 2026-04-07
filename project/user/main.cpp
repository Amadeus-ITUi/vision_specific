#include "zf_common_headfile.h"
#include "vision_thread.h"
#include "driver/vision/vision_assistant_udp.h"
#include "driver/vision/vision_config.h"
#include "driver/vision/vision_infer_async.h"
#include "driver/vision/vision_transport.h"

#include <chrono>
#include <thread>

volatile sig_atomic_t g_should_exit = 0;

namespace
{
bool g_cleanup_done = false;

void cleanup_once()
{
    if (g_cleanup_done)
    {
        return;
    }

    vision_thread_cleanup();
    vision_assistant_udp_cleanup();
    vision_transport_udp_cleanup();
    g_cleanup_done = true;
}
} // namespace

void sigint_handler(int signum) 
{
    (void)signum;
    g_should_exit = 1;
}

void cleanup()
{
    cleanup_once();
}

int main(int, char**) 
{
    signal(SIGINT, sigint_handler);

    if (g_vision_runtime_config.assistant_udp_enabled)
    {
        if (!vision_assistant_udp_init(g_vision_runtime_config.assistant_server_ip,
                                       g_vision_runtime_config.assistant_server_port))
        {
            printf("[ASSISTANT_UDP] init failed ip=%s port=%u\r\n",
                   g_vision_runtime_config.assistant_server_ip,
                   static_cast<unsigned int>(g_vision_runtime_config.assistant_server_port));
        }
        else
        {
            printf("[ASSISTANT_UDP] ready=1 ip=%s port=%u\r\n",
                   g_vision_runtime_config.assistant_server_ip,
                   static_cast<unsigned int>(g_vision_runtime_config.assistant_server_port));
        }
    }
    else
    {
        printf("[ASSISTANT_UDP] disabled\r\n");
    }

    if (!vision_transport_udp_init(g_vision_runtime_config.udp_web_server_ip,
                                   g_vision_runtime_config.udp_web_video_port,
                                   g_vision_runtime_config.udp_web_meta_port))
    {
        printf("[UDP_WEB] init failed\r\n");
    }
    vision_transport_udp_set_enabled(g_vision_runtime_config.udp_web_enabled);      // UDP 视频发送开关
    vision_transport_udp_set_max_fps(g_vision_runtime_config.udp_web_max_fps);       // UDP 视频发送限频
    vision_transport_udp_set_tcp_enabled(g_vision_runtime_config.udp_web_tcp_enabled); // TCP 状态发送开关
        printf("[UDP_WEB] enabled=%d server=%s video=%u meta=%u fps=%u gray=%d rgb=%d\r\n",
           vision_transport_udp_is_enabled() ? 1 : 0,
           g_vision_runtime_config.udp_web_server_ip,
           static_cast<unsigned int>(g_vision_runtime_config.udp_web_video_port),
           static_cast<unsigned int>(g_vision_runtime_config.udp_web_meta_port),
           static_cast<unsigned int>(vision_transport_udp_get_max_fps()),
           g_vision_runtime_config.udp_web_send_gray_jpeg ? 1 : 0,
            g_vision_runtime_config.udp_web_send_rgb_jpeg ? 1 : 0);

    LQ_NCNN ncnn;
    bool ncnn_ready = vision_infer_init_default_model(ncnn);
    if (!vision_thread_init(g_vision_runtime_config.camera_device, &ncnn, ncnn_ready))
    {
        cleanup();
        return -1;
    }

    // 纯视觉主链仅保留线程级发送与推理开关配置。
    vision_thread_set_send_mode(static_cast<vision_thread_send_mode_enum>(g_vision_runtime_config.send_mode));
    vision_thread_set_send_max_fps(g_vision_runtime_config.send_max_fps);
    vision_thread_set_infer_enabled(g_vision_runtime_config.infer_enabled);
        vision_thread_set_ncnn_enabled(g_vision_runtime_config.ncnn_enabled);
    vision_thread_set_client_sender_enabled(g_vision_runtime_config.client_sender_enabled);
    vision_thread_set_roi_capture_mode(g_vision_runtime_config.roi_capture_mode);

        printf("[VISION] running mode=%d fps=%u red_detect=%d ncnn=%d client_send=%d roi_capture=%d\r\n",
           static_cast<int>(vision_thread_get_send_mode()),
           static_cast<unsigned int>(vision_thread_get_send_max_fps()),
           vision_thread_infer_enabled() ? 1 : 0,
            vision_thread_ncnn_enabled() ? 1 : 0,
           vision_thread_client_sender_enabled() ? 1 : 0,
           vision_thread_roi_capture_mode_enabled() ? 1 : 0);

    while(!g_should_exit)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (g_should_exit)
    {
        printf("收到Ctrl+C,程序即将退出\n");
    }
    cleanup_once();
    return 0;
}
