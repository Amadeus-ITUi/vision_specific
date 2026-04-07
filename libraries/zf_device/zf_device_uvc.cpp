#include "zf_device_uvc.h"


#include <opencv2/imgproc/imgproc.hpp>  // for cv::cvtColor
#include <opencv2/highgui/highgui.hpp> // for cv::VideoCapture
#include <opencv2/opencv.hpp>

#include <iostream> // for std::cerr
#include <fstream>  // for std::ofstream
#include <iostream>
#include <opencv2/opencv.hpp>
#include <thread>
#include <chrono>
#include <atomic>

using namespace cv;

cv::Mat frame_rgb;      // 构建opencv对象 彩色

uint8_t *rgay_image;    // 灰度图像数组指针
uint8_t *rgb565_image;  // RGB565图像数组指针
uint8_t *bgr_image;


VideoCapture cap;

int8 uvc_camera_init_with_config(const char *path, uint16 width, uint16 height, uint16 fps)
{
    cap.open(path);

    if(!cap.isOpened())
    {
        printf("find uvc camera error.\r\n");
        return -1;
    } 
    else 
    {
        printf("find uvc camera Successfully.\r\n");
    }

    const uint16 req_width = (width > 0) ? width : static_cast<uint16>(UVC_WIDTH);
    const uint16 req_height = (height > 0) ? height : static_cast<uint16>(UVC_HEIGHT);
    const uint16 req_fps = (fps > 0) ? fps : static_cast<uint16>(UVC_FPS);

    cap.set(CAP_PROP_FOURCC, VideoWriter::fourcc('M', 'J', 'P', 'G'));  // 设置格式
    cap.set(CAP_PROP_FRAME_WIDTH, req_width);                            // 设置摄像头宽度
    cap.set(CAP_PROP_FRAME_HEIGHT, req_height);                          // 设置摄像头高度
    cap.set(CAP_PROP_FPS, req_fps);                                      // 设置采集帧率

    printf("get uvc width = %f.\r\n",  cap.get(CAP_PROP_FRAME_WIDTH));
    printf("get uvc height = %f.\r\n", cap.get(CAP_PROP_FRAME_HEIGHT));
    printf("get uvc fps = %f.\r\n",    cap.get(CAP_PROP_FPS));

    return 0;
}

int8 uvc_camera_init(const char *path)
{
    return uvc_camera_init_with_config(path,
                                       static_cast<uint16>(UVC_WIDTH),
                                       static_cast<uint16>(UVC_HEIGHT),
                                       static_cast<uint16>(UVC_FPS));
}


int8 wait_image_refresh()
{
    try 
    {
        // 阻塞式等待图像刷新
        cap >> frame_rgb;
        if (!frame_rgb.isContinuous()) {
            frame_rgb = frame_rgb.clone();
        }
        bgr_image = frame_rgb.ptr<uint8_t>(0);
        // cap.read(frame_rgb);
        if (frame_rgb.empty()) 
        {
            std::cerr << "未获取到有效图像帧" << std::endl;
            return -1;
        }
    } 
    catch (const cv::Exception& e) 
    {
        std::cerr << "OpenCV 异常: " << e.what() << std::endl;
        return -1;
    }
    // 当前视觉主链路只消费BGR彩图；灰度/二值/RGB565均在后级按处理分辨率生成。
    rgay_image = nullptr;
    rgb565_image = nullptr;

    return 0;
}



