#ifndef FCM_ANDROID_NET_H
#define FCM_ANDROID_NET_H

#include "scenes.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

enum { DISPLAY_PORT = 47680, MONITOR_PORT = 47681, GAME_PORT = 47682 };

static bool private_address(struct in_addr address)
{
    uint32_t a = ntohl(address.s_addr);
    return a >> 24 == 10 || a >> 20 == 0xac1 || a >> 16 == 0xc0a8;
}

/* One phone per run. The default listener is reachable only on this machine. */
static int open_link(const char *ip, uint16_t port, const char *button)
{
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, ip ? ip : "127.0.0.1", &local.sin_addr) != 1 ||
        (ip && !private_address(local.sin_addr))) {
        fprintf(stderr, "Bind to this computer's private LAN IPv4 address.\n");
        return -1;
    }
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) {
        perror("socket");
        return -1;
    }
    int yes = 1;
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) ||
        bind(listener, (struct sockaddr *)&local, sizeof local) || listen(listener, 1)) {
        perror("listen");
        close(listener);
        return -1;
    }
    printf("Listening on %s:%d. Tap %s in FCMCPUx Display.\n",
           ip ? ip : "127.0.0.1", (int)port, button);
    fflush(stdout);
    int fd = accept(listener, NULL, NULL);
    if (fd < 0) perror("accept");
    close(listener);
    if (fd < 0) return -1;
    struct timeval timeout = {.tv_sec = 5};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout) ||
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes)) {
        perror("setsockopt");
        close(fd);
        return -1;
    }
    return fd;
}

/* TCP can split either the record or its 64-byte touch reply at any byte. */
static bool transfer(int fd, uint8_t *p, size_t bytes, bool sending)
{
    while (bytes) {
        ssize_t n = sending ? send(fd, p, bytes, 0) : recv(fd, p, bytes, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            if (!n) errno = ECONNRESET;
            return false;
        }
        p += n;
        bytes -= (size_t)n;
    }
    return true;
}

static bool exchange_frame(int fd, uint8_t *data, size_t bytes, FcmTouch *touch)
{
    uint8_t reply[FCM_DISPLAY_PACKET];
    if (!transfer(fd, data, bytes, true) || !transfer(fd, reply, sizeof reply, false)) return false;
    if (!fcm_touch_decode(reply, sizeof reply, touch) || touch->x >= WIDTH || touch->y >= HEIGHT) {
        errno = EPROTO;
        return false;
    }
    return true;
}

#endif
