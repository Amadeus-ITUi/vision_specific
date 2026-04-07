#ifndef VISION_IMAGE_PROCESSOR_H_
#define VISION_IMAGE_PROCESSOR_H_

#include "zf_common_headfile.h"

#define VISION_DOWNSAMPLED_WIDTH 160
#define VISION_DOWNSAMPLED_HEIGHT 120

bool vision_image_processor_init(const char *camera_path);
void vision_image_processor_cleanup();
bool vision_image_processor_process_step();

void vision_image_processor_set_undistort_enabled(bool enabled);
bool vision_image_processor_undistort_enabled();

void vision_image_processor_get_last_perf_us(uint32 *capture_wait_us,
                                             uint32 *preprocess_us,
                                             uint32 *otsu_us,
                                             uint32 *postprocess_us,
                                             uint32 *total_us);
uint8 vision_image_processor_get_last_otsu_threshold();
void vision_image_processor_get_last_red_detect_us(uint32 *red_detect_us);

const uint8 *vision_image_processor_gray_image();
const uint8 *vision_image_processor_binary_u8_image();
const uint8 *vision_image_processor_bgr_image();
const uint8 *vision_image_processor_bgr_full_image();
const uint8 *vision_image_processor_rgb565_image();

const uint8 *vision_image_processor_gray_downsampled_image();
const uint8 *vision_image_processor_binary_downsampled_u8_image();
const uint8 *vision_image_processor_bgr_downsampled_image();
const uint8 *vision_image_processor_rgb565_downsampled_image();

void vision_image_processor_get_boundaries(uint16 **x1, uint16 **x2, uint16 **x3,
                                           uint16 **y1, uint16 **y2, uint16 **y3,
                                           uint16 *dot_num);

void vision_image_processor_get_red_rect(bool *found, int *x, int *y, int *w, int *h, int *cx, int *cy);
int vision_image_processor_get_red_rect_area();
void vision_image_processor_set_red_rect(bool found, int x, int y, int w, int h, int cx, int cy, int area);
void vision_image_processor_set_last_red_detect_us(uint32 red_detect_us);

void vision_image_processor_set_ncnn_roi(bool valid, int x, int y, int w, int h);
void vision_image_processor_get_ncnn_roi(bool *valid, int *x, int *y, int *w, int *h);

#endif
