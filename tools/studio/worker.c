/* A reloadable scene runs in a child process. The supervisor owns the device,
 * last complete frame and state snapshot. Leave stdout/stderr for the app. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include "tiles.h"
#include "weather.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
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

static void report(FILE *out, const FcmStage *s, uint64_t elapsed, size_t bytes, const Weather *w,
                   unsigned rejected)
{
    fprintf(out, "{\"rejected\":%u,\"controls\":%u,\"videos\":[",rejected,w ? w->controls : 0);
    if (w && w->webcast>0 && w->webcast<=w->missions.count) {
        const Launch *launch=&w->missions.launches[w->webcast-1];
        for (int i=0; i<launch->videos; ++i) {
            fputs(i ? ",[" : "[",out);
            quote(out,launch->video[i].title);
            fputc(',',out);
            quote(out,launch->video[i].url);
            fputc(']',out);
        }
    }
    fprintf(out, "],\"place_prompt\":%d,\"weather\":%u,\"failed\":%u,\"updated\":[",
            w ? w->place_prompt : 0, w ? w->request : 0, w ? w->failed : 0);
    for (int i=0; w && i<PRODUCTS; ++i) fprintf(out, "%s%u", i ? "," : "", w->at[i]);
    fprintf(out, "],\"bytes\":%zu,\"ns\":%" PRIu64 ",\"calls\":%u,\"selected\":%d,\"reused\":%d,"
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
    fprintf(out, "{\"schema\":%u,\"size\":%zu,\"weather\":%d,\"name\":",
            fcm_app.schema, fcm_app.state_size, FCM_APP_WEATHER);
    quote(out, fcm_app.name);
    fputs("}\n", out);
    fflush(out);
    if (fread(state, 1, fcm_app.state_size, in) != fcm_app.state_size) return 1;

    _Static_assert(RASTER_SCALE == 1, "Studio v1 encodes a 1200 x 540 frame");
    static uint16_t pixels[VIEW_PIXELS], previous[VIEW_PIXELS];
    static uint8_t tiles[MAX_FRAME];
#if FCM_APP_WEATHER
    static Weather cache;
    Weather *weather = &cache;
#else
    Weather *weather = NULL;
#endif
    FcmStage s = {.clock_ns = now_ns};
    bool first = true;
    char line[512];
    while (fgets(line, sizeof line, in)) {
        FcmInput input = {0};
        int down, remote, studio, paused, inspect;
        unsigned utc, failed, count, second;
        int ticket;
        double lat, lon;
        if (sscanf(line, "%f %hu %hu %d %d %d %f %f %u %f %f %d %d %u %u %u %d %lf %lf %u", &input.seconds,
                   &input.touch.x, &input.touch.y, &down, &remote, &studio, &input.cpu,
                   &input.ram, &s.theme, &s.speed, &s.scale, &paused, &inspect,
                   &utc, &failed, &count, &ticket, &lat, &lon, &second) != 20 ||
            second>=60 || count > PRODUCTS || (count && !weather)) return 1;
        if (weather) {
            weather->now = utc;
            weather->second = second;
            weather->failed = failed;
            weather->request = 0;
            weather->webcast = 0;
            weather->place_reply = ticket;
            weather->place_lat = lat;
            weather->place_lon = lon;
        }
        unsigned rejected = 0;
        for (unsigned i=0; i<count; ++i) {
            if (fread(tiles,1,4,in) != 4) return 1;
            unsigned n = weather_u32(tiles);
            if (!n || n>MAX_UPDATE || fread(tiles,1,n,in)!=n || tiles[0]>=PRODUCTS) return 1;
            /* A bad product leaves its previous snapshot intact. The rest
             * of this frame, including other downloads, can still render. */
            if (!weather_update(weather,tiles,n)) {
                rejected |= 1u<<tiles[0];
                weather->failed |= 1u<<tiles[0];
            }
        }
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
        if (!fcm_begin(&s, view_frame(pixels), input)) return 1;
        fcm_app.frame(&s, state, weather);
        fcm_end(&s);
        uint64_t elapsed = now_ns() - start;
        size_t size = MAP_BYTES;
        if (s.reused) memset(tiles, 0, MAP_BYTES);
        else {
            size = encode_tiles(tiles, pixels, first ? NULL : previous);
            memcpy(previous, pixels, sizeof pixels);
        }
        s.retained = !s.inspecting && !s.overflow;
        first = false;
        report(out, &s, elapsed, size, weather, rejected);
        fwrite(state, 1, fcm_app.state_size, out);
        fwrite(tiles, 1, size, out);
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
