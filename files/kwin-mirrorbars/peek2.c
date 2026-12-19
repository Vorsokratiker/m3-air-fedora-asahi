// peek2 CARD N: sample the shown framebuffer N times; per distinct fb id report margin contents (AR30).
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
int main(int c, char **v) {
    int fd = open(v[1], O_RDWR), n = c > 2 ? atoi(v[2]) : 50; uint32_t seen[16]; int ns = 0;
    drmModeRes *r = drmModeGetResources(fd); if (!r) { perror("res"); return 1; }
    for (int it = 0; it < n; it++, usleep(15000)) {
        drmModeCrtc *k = drmModeGetCrtc(fd, r->crtcs[0]); if (!k || !k->buffer_id) continue;
        int known = 0; for (int i = 0; i < ns; i++) known |= seen[i] == k->buffer_id; if (known || ns == 16) { drmModeFreeCrtc(k); continue; }
        seen[ns++] = k->buffer_id;
        drmModeFB2 *f = drmModeGetFB2(fd, k->buffer_id); if (!f || !f->handles[0]) { printf("fb %u: no handle\n", k->buffer_id); continue; }
        int pfd; if (drmPrimeHandleToFD(fd, f->handles[0], O_RDONLY, &pfd)) { perror("prime"); continue; }
        size_t len = (size_t)f->pitches[0] * f->height; uint8_t *p = mmap(0, len, PROT_READ, MAP_SHARED, pfd, 0); if (p == MAP_FAILED) { perror("mmap"); continue; }
        uint32_t w = f->width, h = f->height, m = (w - (uint32_t)((double)h * 2560 / 1600 + .5)) / 2;
        long lz = 0, ln = 0, rz = 0, rn = 0; uint32_t rs = 0, rmin = w, rmax = 0, ymin = h, ymax = 0;
        for (uint32_t y = 0; y < h; y++) { uint32_t *q = (uint32_t *)(p + (size_t)y * f->pitches[0]);
            for (uint32_t x = 0; x < m; x++) q[x] ? ln++ : lz++;
            for (uint32_t x = w - m; x < w; x++) if (q[x]) { rn++; rs = q[x]; if (x < rmin) rmin = x; if (x > rmax) rmax = x; if (y < ymin) ymin = y; if (y > ymax) ymax = y; } else rz++; }
        printf("fb %u %ux%u fmt %.4s margin %u px: left zero %ld nonzero %ld | right zero %ld nonzero %ld", k->buffer_id, w, h, (char *)&f->pixel_format, m, lz, ln, rz, rn);
        if (rn) printf(" (x %u..%u, y %u..%u, sample %08x)", rmin, rmax, ymin, ymax, rs);
        uint32_t *q0 = (uint32_t *)(p + (size_t)(h / 2) * f->pitches[0]); printf(" | mid row px: [0]=%08x [m-1]=%08x [m]=%08x [w-m-1]=%08x [w-m]=%08x [w-1]=%08x\n", q0[0], q0[m-1], q0[m], q0[w-m-1], q0[w-m], q0[w-1]);
        { char nm[64]; snprintf(nm, sizeof nm, "/tmp/fb%u.ppm", k->buffer_id); FILE *o = fopen(nm, "wb"); uint32_t x0 = w - 400;
          fprintf(o, "P6 %u %u 255\n", w - x0, h); for (uint32_t y = 0; y < h; y++) { uint32_t *q = (uint32_t *)(p + (size_t)y * f->pitches[0]);
            for (uint32_t x = x0; x < w; x++) { uint8_t t[3] = { q[x] >> 22, q[x] >> 12, q[x] >> 2 }; fwrite(t, 1, 3, o); } } fclose(o); }
        munmap(p, len); close(pfd);
    }
    printf("%d distinct framebuffers in %d samples\n", ns, n);
}
