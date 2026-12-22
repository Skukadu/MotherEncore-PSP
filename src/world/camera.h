#ifndef ENCORE_CAMERA_H
#define ENCORE_CAMERA_H

#include "world/pak_types.h"

void camera_compute(const WorldMap *m, float target_x, float target_y, float *out_cam_x, float *out_cam_y);

#endif