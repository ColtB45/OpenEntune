/*
 * screen_watch - sample the 13.5CY display and print visibility transitions.
 *
 *   screen_watch [count] [delay_ms]
 *
 *   count     samples to take, default 100
 *   delay_ms  milliseconds between samples, default 100
 *
 * Uses a QNX Screen display-manager context, readback pixmap and
 * screen_read_display().  Each line reports CLOCK_MONOTONIC seconds,
 * read status, a sparse-grid CRC (for detecting UI changes) and the
 * center pixel.  Intended for measuring HOME show/hide latency together
 * with the daemon's OPENENTUNE_TEST_HOME_FILE hook; see tools/README.md.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <screen/screen.h>

#define SCREEN_DISPLAY_MANAGER_CONTEXT (1 << 3)
#define WIDTH 800
#define HEIGHT 480

static unsigned sampleCrc(const unsigned char *ptr, int stride) {
  unsigned crc = 0;
  for (int y = 0; y < HEIGHT; y += 8) {
    const unsigned char *row = ptr + (size_t)y * stride;
    for (int x = 0; x < WIDTH; x += 8) {
      const unsigned char *p = row + x * 4;
      crc = crc * 33u + p[0];
      crc = crc * 33u + p[1];
      crc = crc * 33u + p[2];
      crc = crc * 33u + p[3];
    }
  }
  return crc;
}

int main(int argc, char **argv) {
  int count = argc > 1 ? atoi(argv[1]) : 100;
  int delayMs = argc > 2 ? atoi(argv[2]) : 100;
  if (count <= 0 || delayMs < 0) {
    fprintf(stderr, "usage: %s [count] [delay_ms]\n", argv[0]);
    return 2;
  }

  setvbuf(stdout, NULL, _IOLBF, 0);

  screen_context_t ctx = 0;
  if (screen_create_context(&ctx, SCREEN_DISPLAY_MANAGER_CONTEXT) != 0) {
    fprintf(stderr, "screen_watch: create_context failed: errno %d\n", errno);
    return 1;
  }

  screen_display_t disp = 0;
  if (screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS,
                                      (void **)&disp) != 0 ||
      disp == 0) {
    fprintf(stderr, "screen_watch: no display found: errno %d\n", errno);
    screen_destroy_context(ctx);
    return 1;
  }

  screen_pixmap_t pix = 0;
  if (screen_create_pixmap(&pix, ctx) != 0) {
    fprintf(stderr, "screen_watch: create_pixmap failed: errno %d\n", errno);
    screen_destroy_context(ctx);
    return 1;
  }

  int size[2] = {WIDTH, HEIGHT};
  int fmt = SCREEN_FORMAT_RGBA8888;
  int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE;
  screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_BUFFER_SIZE, size);
  screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_FORMAT, &fmt);
  screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_USAGE, &usage);
  if (screen_create_pixmap_buffer(pix) != 0) {
    fprintf(stderr, "screen_watch: create_pixmap_buffer failed: errno %d\n",
            errno);
    screen_destroy_pixmap(pix);
    screen_destroy_context(ctx);
    return 1;
  }

  screen_buffer_t buf = 0;
  if (screen_get_pixmap_property_pv(pix, SCREEN_PROPERTY_RENDER_BUFFERS,
                                    (void **)&buf) != 0 ||
      buf == 0) {
    fprintf(stderr, "screen_watch: no render buffer\n");
    screen_destroy_pixmap(pix);
    screen_destroy_context(ctx);
    return 1;
  }

  void *ptr = 0;
  int stride = 0;
  screen_get_buffer_property_pv(buf, SCREEN_PROPERTY_POINTER, &ptr);
  screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_STRIDE, &stride);
  if (ptr == 0 || stride <= 0) {
    fprintf(stderr, "screen_watch: unusable buffer\n");
    screen_destroy_pixmap(pix);
    screen_destroy_context(ctx);
    return 1;
  }

  printf("# screen_watch %dx%d count=%d delay_ms=%d\n", WIDTH, HEIGHT, count,
         delayMs);

  for (int i = 0; i < count; ++i) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long long ms =
        (long long)(ts.tv_sec % 100000) * 1000 + ts.tv_nsec / 1000000;

    errno = 0;
    int rc = screen_read_display(disp, buf, 0, NULL, 0);
    unsigned crc = 0;
    unsigned r = 0, g = 0, b = 0, a = 0;
    if (rc == 0) {
      crc = sampleCrc((const unsigned char *)ptr, stride);
      const unsigned char *c =
          (const unsigned char *)ptr + (size_t)(HEIGHT / 2) * stride +
          (WIDTH / 2) * 4;
      r = c[0];
      g = c[1];
      b = c[2];
      a = c[3];
    }
    printf("%lld.%03lld rc=%d errno=%d crc=%08x c=%u,%u,%u,%u\n",
           ms / 1000, ms % 1000, rc, rc == 0 ? 0 : errno, crc, r, g, b, a);

    if (i + 1 < count && delayMs > 0) {
      usleep((useconds_t)delayMs * 1000);
    }
  }

  screen_destroy_pixmap(pix);
  screen_destroy_context(ctx);
  return 0;
}
