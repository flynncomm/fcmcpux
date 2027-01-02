/* A reloadable scene runs in a child process. The supervisor owns the device,
 * last complete frame and state snapshot. Leave stdout/stderr for the app. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef FCM_STUDIO_OBSERVE
#define FCM_STUDIO_OBSERVE 1
#endif
#include "tiles.h"
#ifdef FCM_TEST_WIDTH
#include "scene.h"
#endif
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif

#ifndef FCM_APP_HOST_STATS
#define FCM_APP_HOST_STATS 1
#endif

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000 + (uint64_t)ts.tv_nsec;
}

static void sample(FcmInput *input)
{
    static float cpu = -1, ram = -1;
#ifdef __APPLE__
    static uint64_t next;
    static host_cpu_load_info_data_t previous;
    uint64_t now = now_ns();
    if (now >= next) {
        mach_port_t host = mach_host_self();
        host_cpu_load_info_data_t ticks;
        mach_msg_type_number_t n = HOST_CPU_LOAD_INFO_COUNT;
        if (host_statistics(host, HOST_CPU_LOAD_INFO, (host_info_t)&ticks, &n) == KERN_SUCCESS) {
            unsigned total = 0, idle = ticks.cpu_ticks[CPU_STATE_IDLE] - previous.cpu_ticks[CPU_STATE_IDLE];
            for (int i=0; i<CPU_STATE_MAX; ++i) total += ticks.cpu_ticks[i] - previous.cpu_ticks[i];
            if (total && next) cpu = 1 - (float)idle / (float)total;
            previous = ticks;
        }
        vm_statistics64_data_t vm;
        uint64_t bytes;
        size_t size = sizeof bytes;
        n = HOST_VM_INFO64_COUNT;
        if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &n) == KERN_SUCCESS &&
            sysctlbyname("hw.memsize", &bytes, &size, NULL, 0) == 0 && bytes) {
            uint64_t pages = (uint64_t)vm.active_count + vm.wire_count + vm.compressor_page_count;
            ram = (float)(pages * vm_page_size) / (float)bytes;
            if (ram > 1) ram = 1;
        }
        mach_port_deallocate(mach_task_self(), host);
        next = now + 1000000000;
    }
#endif
    input->cpu = cpu;
    input->ram = ram;
}

static void quote(FILE *out, const char *p)
{
    fputc('"', out);
    for (; *p; ++p) {
        if (*p == '"' || *p == '\\') fputc('\\', out);
        if ((unsigned char)*p < 32) fprintf(out, "\\u%04x", (unsigned char)*p);
        else fputc(*p, out);
    }
    fputc('"', out);
}

static struct {
    char name[FCM_STAGE_ID_MAX+1];
    int64_t value;
} samples[FCM_STAGE_REGIONS];
static int sample_count;
static bool invalid_sample;

void fcm_observe(const char *name, int64_t value)
{
    if (!name || !*name || strlen(name) > FCM_STAGE_ID_MAX || sample_count == FCM_STAGE_REGIONS) {
        invalid_sample = true;
        return;
    }
    for (int i = 0; i < sample_count; ++i) {
        if (strcmp(samples[i].name, name) == 0) { invalid_sample = true; return; }
    }
    strcpy(samples[sample_count].name, name);
    samples[sample_count++].value = value;
}

#ifdef FCM_STUDIO_ADAPTER
#include "studio_adapter.h"
#endif

static void report(FILE *out, const FcmStage *s, uint64_t elapsed, size_t bytes, const FcmServices *services)
{
    fputc('{', out);
#ifdef FCM_STUDIO_ADAPTER
    report_services(out, services);
#else
    (void)services;
#endif
    fprintf(out, "\"invalid_sample\":%d,\"observations\":{", invalid_sample);
    for (int i = 0; i < sample_count; ++i) {
        if (i) fputc(',', out);
        quote(out, samples[i].name);
        fprintf(out, ":%" PRId64, samples[i].value);
    }
    fputs("},\"capture\":", out);
    if (s->capture) quote(out, s->active_id);
    else fputs("null", out);
    fputc(',', out);
    fprintf(out, "\"bytes\":%zu,\"ns\":%" PRIu64 ",\"calls\":%u,\"selected\":%d,\"reused\":%d,"
            "\"overflow\":%d,\"cpu\":%.9g,\"ram\":%.9g,\"theme\":%u,\"speed\":%.9g,"
            "\"scale\":%.9g,\"paused\":%d,\"inspect\":%d,\"regions\":[",
            bytes, elapsed, s->canvas.calls, s->selected, s->reused, s->overflow,
            (double)s->input.cpu, (double)s->input.ram, s->theme, (double)s->speed,
            (double)s->scale, s->paused, s->inspecting);
    for (int i=0; i<s->count; ++i) {
        const FcmRegion *r = &s->regions[i];
        fprintf(out, "%s{\"id\":", i ? "," : "");
        quote(out, r->id);
        fputs(",\"file\":", out);
        quote(out, r->file);
        fprintf(out, ",\"line\":%d,\"rect\":[%d,%d,%d,%d],\"calls\":%u,\"ns\":%" PRIu64 "}",
                r->line, r->x, r->y, r->w, r->h, r->calls, r->ns);
    }
    fputs("]}\n", out);
}

static int render(FILE *in, FILE *out, void *state)
{
    fputc('{', out);
#ifdef FCM_TEST_WIDTH
    /* Test the native layout at its exact raster, including partial tiles.
     * Only the local test driver receives raw rows. USB stays on Studio v1. */
    SceneSize size = scene_size(FCM_TEST_WIDTH, FCM_TEST_HEIGHT, FCM_ADAPTIVE);
    static uint16_t pixels[540*2160];
    FcmFrame frame = {pixels, 540*2160, (size_t)size.width, (uint16_t)size.width, (uint16_t)size.height, false};
    fprintf(out, "\"raster\":[%d,%d],\"period_ns\":%" PRIu64 ",",
            size.width, size.height, scene_period_ns(FCM_FPS));
#else
    static uint16_t pixels[VIEW_PIXELS], previous[VIEW_PIXELS];
    static uint8_t tiles[MAX_FRAME];
    FcmFrame frame = view_frame(pixels);
    bool first = true;
#endif
    fprintf(out, "\"schema\":%u,\"size\":%zu,\"name\":",
             fcm_app.schema, fcm_app.state_size);
    quote(out, fcm_app.name);
    fputs("}\n", out);
    fflush(out);
    if (fread(state, 1, fcm_app.state_size, in) != fcm_app.state_size) return 1;

    _Static_assert(RASTER_SCALE == 1, "Studio v1 encodes a 1200 x 540 frame");
    FcmStage s = {.clock_ns = now_ns};
    char line[512];
    while (fgets(line, sizeof line, in)) {
        FcmInput input = {0};
        int down, remote, studio, paused, inspect;
        int offset = 0;
        if (sscanf(line, "%f %hu %hu %d %d %d %f %f %u %f %f %d %d%n", &input.seconds,
                   &input.touch.x, &input.touch.y, &down, &remote, &studio, &input.cpu,
                   &input.ram, &s.theme, &s.speed, &s.scale, &paused, &inspect, &offset) != 13) return 1;
        FcmServices *services = NULL;
#ifdef FCM_STUDIO_ADAPTER
        services = read_services(in, line + offset, tiles);
        if (!services) return 1;
#else
        if (line[offset] != '\n') return 1;
#endif
        /* A disconnected input device must not turn a pending tap into a click. */
        if (down == 2) fcm_cancel(&s);
        input.touch.pressed = down == 1;
        input.remote = remote != 0;
        input.studio = studio != 0;
        if (input.cpu == -2) {
            if (FCM_APP_HOST_STATS) sample(&input);
            else input.cpu = input.ram = -1;
        }
        s.paused = paused != 0;
        s.inspecting = inspect != 0;
        uint64_t start = now_ns();
        if (!fcm_begin(&s, frame, input)) return 1;
        sample_count = 0;
        invalid_sample = false;
        fcm_app.frame(&s, state, services);
        fcm_end(&s);
        uint64_t elapsed = now_ns() - start;
#ifdef FCM_TEST_WIDTH
        const void *data = pixels;
        size_t bytes = (size_t)frame.width * frame.height * sizeof *pixels;
#else
        const void *data = tiles;
        size_t bytes = MAP_BYTES;
        if (s.reused) memset(tiles, 0, MAP_BYTES);
        else {
            bytes = encode_tiles(tiles, pixels, first ? NULL : previous);
            memcpy(previous, pixels, sizeof pixels);
        }
        first = false;
#endif
        s.retained = !s.inspecting && !s.overflow;
        report(out, &s, elapsed, bytes, services);
        fwrite(state, 1, fcm_app.state_size, out);
        fwrite(data, 1, bytes, out);
        if (fflush(out) != 0) break;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2 || !fcm_application_valid(&fcm_app)) return 1;
    int fd = atoi(argv[1]);
    if (fd < 0) return 1;
    FILE *in = fdopen(fd, "rb");
    if (!in) return 1;
    int writer = dup(fd);
    FILE *out = writer < 0 ? NULL : fdopen(writer, "wb");
    if (!out) {
        if (writer >= 0) close(writer);
        fclose(in);
        return 1;
    }
    void *state = malloc(fcm_app.state_size);
    int status = state ? render(in, out, state) : 1;
    free(state);
    fclose(in);
    fclose(out);
    return status;
}
