#include <lvgl.h>

#include <assert.h>
#include <errno.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define BUFFER_CNT 2
#define DRM_FOURCC 0
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
enum { WIDTH = 32, HEIGHT = 48, BPP = LV_LINUX_DRM_STAGING ? 2 : 4, PITCH = WIDTH * BPP + 16 };

typedef struct {
    uint8_t *map;
    uint32_t pitch;
    size_t size;
} drm_buffer_t;

typedef struct {
    int fd, width, height, mmWidth;
    drm_buffer_t drm_bufs[BUFFER_CNT], *act_buf;
    uint8_t next_buf, *render_buf;
    size_t render_buf_size;
} drm_dev_t;

static uint8_t scanout[BUFFER_CNT][HEIGHT * PITCH];
static int flips;

static int drm_setup(drm_dev_t *dev, const char *file, int64_t connector, unsigned fourcc)
{
    (void)file;
    (void)connector;
    (void)fourcc;
    dev->width = WIDTH;
    dev->height = HEIGHT;
    return 0;
}

static int drm_setup_buffers(drm_dev_t *dev)
{
    memset(scanout, 0xa5, sizeof(scanout));
    for (int i = 0; i < BUFFER_CNT; ++i)
        dev->drm_bufs[i] = (drm_buffer_t){scanout[i], PITCH, sizeof(scanout[i])};
    return 0;
}

static int drm_dmabuf_set_plane(drm_dev_t *dev, drm_buffer_t *buf)
{
    assert(buf == &dev->drm_bufs[flips % BUFFER_CNT]);
    ++flips;
    return 0;
}

static void drm_rotation_event_cb(lv_event_t *event);
#include "drm_callbacks.inc"

static void flush_wait(lv_display_t *display)
{
    lv_display_flush_ready(display);
}

static void check_frame(lv_display_t *display, drm_dev_t *dev)
{
    const int before = flips;
    lv_refr_now(display);
    assert(flips == before + 1);
    assert(!dev->act_buf);
    const uint8_t *frame = scanout[before % BUFFER_CNT];
    const int width = lv_display_get_horizontal_resolution(display);
    const int height = lv_display_get_vertical_resolution(display);
    const uint32_t stride = lv_draw_buf_width_to_stride(width, lv_display_get_color_format(display));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            lv_area_t pixel = {x, y, x, y};
            lv_display_rotate_area(display, &pixel);
            assert(memcmp(frame + pixel.y1 * PITCH + pixel.x1 * BPP,
                          dev->render_buf + y * stride + x * BPP, BPP) == 0);
        }
    }
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = WIDTH * BPP; x < PITCH; ++x)
            assert(frame[y * PITCH + x] == 0xa5);
}

int main(void)
{
    lv_init();
    drm_dev_t dev = {.fd = -1};
    lv_display_t *display = lv_display_create(WIDTH, HEIGHT);
    lv_display_set_color_format(display, BPP == 2 ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_driver_data(display, &dev);
    lv_display_set_flush_cb(display, drm_flush);
    lv_display_set_flush_wait_cb(display, flush_wait);
    assert(lv_linux_drm_set_file(display, "fake", -1) == LV_RESULT_OK);

    lv_obj_t *mark = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(mark);
    lv_obj_set_size(mark, 8, 5);
    lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(mark, lv_color_hex(0x123456), 0);
    const lv_display_rotation_t rotations[] = {LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90,
        LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270, LV_DISPLAY_ROTATION_0};
    for (size_t i = 0; i < sizeof(rotations) / sizeof(rotations[0]); ++i) {
        if (i) lv_display_set_rotation(display, rotations[i]);
        const bool direct = !LV_LINUX_DRM_STAGING && rotations[i] == LV_DISPLAY_ROTATION_0;
        assert(lv_display_get_render_mode(display) ==
               (direct ? LV_DISPLAY_RENDER_MODE_DIRECT : LV_DISPLAY_RENDER_MODE_FULL));
        assert(!lv_display_is_double_buffered(display));
        assert(lv_display_get_buf_active(display)->data == dev.render_buf);
        check_frame(display, &dev);
        /* Disjoint dirty areas must produce one complete frame on the other buffer. */
        lv_obj_set_pos(mark, i % 2 ? 0 : 18, i % 2 ? 0 : 20);
        check_frame(display, &dev);
    }
    lv_display_delete(display);
    assert(munmap(dev.render_buf, dev.render_buf_size) == 0);
    lv_deinit();
    return 0;
}
