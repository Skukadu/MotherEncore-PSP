#include "world/camera.h"
#include "core/gfx.h"

void camera_compute(const WorldMap *m, float target_x, float target_y, float *out_cam_x, float *out_cam_y)
{
    float cx = target_x - (float)(VIRT_WIDTH / 2);
    float cy = target_y - (float)(VIRT_HEIGHT / 2);

    for (u16 i = 0; i < m->hdr.camarea_count; ++i)
    {
        const WorldCamarea *ca = &m->camareas[i];
        if (target_x >= (float)ca->trig_x0 && target_x <= (float)ca->trig_x1 &&
            target_y >= (float)ca->trig_y0 && target_y <= (float)ca->trig_y1)
        {
            float lim_w = (float)(ca->lim_right - ca->lim_left);
            float lim_h = (float)(ca->lim_bottom - ca->lim_top);
            if (lim_w <= (float)VIRT_WIDTH)
            {
                cx = (float)ca->lim_left + (lim_w - (float)VIRT_WIDTH) * 0.5f;
            }
            else
            {
                if (cx < (float)ca->lim_left) cx = (float)ca->lim_left;
                if (cx > (float)ca->lim_right - (float)VIRT_WIDTH) cx = (float)ca->lim_right - (float)VIRT_WIDTH;
            }
            if (lim_h <= (float)VIRT_HEIGHT)
            {
                cy = (float)ca->lim_top + (lim_h - (float)VIRT_HEIGHT) * 0.5f;
            }
            else
            {
                if (cy < (float)ca->lim_top) cy = (float)ca->lim_top;
                if (cy > (float)ca->lim_bottom - (float)VIRT_HEIGHT) cy = (float)ca->lim_bottom - (float)VIRT_HEIGHT;
            }
            cx += (float)ca->off_x;
            cy += (float)ca->off_y;
            break;
        }
    }

    *out_cam_x = cx;
    *out_cam_y = cy;
}