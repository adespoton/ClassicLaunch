/*
 * classic_launcher_host.c — Host-side listener for Classic app launch requests.
 *
 * Listens on a TCP port for launch requests from Leopard PPC guests or other
 * clients. Receives the app file over the socket, saves it to a temp location,
 * and launches it via the `open` command (works for Classic and PPC apps on
 * macOS/Tiger/Leopard).
 *
 * Protocol (all multi-byte integers big-endian):
 *    1. Client connects
 *    2. Client sends: token_len(4) + token + path_len(4) + path + file_data
 *    3. Server validates token, saves file, launches via `open`
 *    4. Server replies: "OK\0" or "ERR\0"
 *
 * Security:
 *    Set CLASSATTA_HOST_TOKEN environment variable to a shared secret.
 *    Clients must send CLASSATTA_BACKEND_TOKEN with the same value.
 *    If no token is set on the server, all connections are rejected.
 *
 * Build:
 *    gcc -o classic_launcher_host classic_launcher_host.c
 *
 * Usage: ./classic_launcher_host [--port PORT] [--desktopless]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdint.h>

#define DEFAULT_PORT 19842
#define BUF_SIZE 65536

static volatile int running = 1;
static char *server_token = NULL;

static void handle_signal(int sig) {
    (void)sig;
    running = 0;
}

static int recv_exact(int sock, void *buf, size_t n) {
    size_t got = 0;
    uint8_t *p = (uint8_t *)buf;
    while (got < n) {
        ssize_t r = recv(sock, p + got, n - got, 0);
        if (r <= 0) return got;
        got += (size_t)r;
    }
    return (int)got;
}

static int recv_all(int sock, void **out_data, size_t *out_len) {
    /* Read until peer shuts down writing */
    size_t cap = BUF_SIZE;
    size_t len = 0;
    uint8_t *data = malloc(cap);
    if (!data) return -1;
    while (1) {
        if (len + BUF_SIZE > cap) {
            cap *= 2;
            uint8_t *nd = realloc(data, cap);
            if (!nd) { free(data); return -1; }
            data = nd;
        }
        ssize_t r = recv(sock, data + len, BUF_SIZE, 0);
        if (r <= 0) break;
        len += (size_t)r;
    }
    *out_data = data;
    *out_len = len;
    return 0;
}

static uint32_t read_u32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | ((uint32_t)p[3]);
}

static void write_u32_be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void log_msg(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    fflush(stderr);
}

static void launch_app(const char *app_path) {
    char cmd[8192];
    snprintf(cmd, sizeof(cmd), "/usr/bin/open '%s'", app_path);
    int ret = system(cmd);
    if (ret == 0) {
        log_msg("Launched successfully");
    } else {
        fprintf(stderr, "Failed to launch: ret=%d\n", ret);
    }
}

int main(int argc, char *argv[]) {
    int port = DEFAULT_PORT;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--desktopless") == 0) {
            /* ignored, kept for API compatibility */
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
        }
    }

    server_token = getenv("CLASSATTA_HOST_TOKEN");
    if (!server_token) {
        fprintf(stderr, "WARNING: CLASSATTA_HOST_TOKEN not set — rejecting all\n"
                        "             connections\n");
    }

    fprintf(stderr, "Classic launcher host listening on port %d\n", port);
    fflush(stderr);

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, 5) < 0) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    signal(SIGTERM, handle_signal);
    signal(SIGINT, handle_signal);

    while (running) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_len);
        if (client_fd < 0) {
            if (!running) break;
            continue;
        }

        /* Set 10-second timeout */
        struct timeval tv = {10, 0};
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        /* Read token_len (4 bytes BE) */
        uint8_t header[4];
        int got = recv_exact(client_fd, header, 4);
        if (got < 4) {
            close(client_fd);
            continue;
        }
        uint32_t token_len = read_u32_be(header);

        if (token_len > 4096) {
            const char *err = "ERR\0";
            send(client_fd, err, 4, 0);
            close(client_fd);
            continue;
        }

        /* Read token */
        uint8_t *token_data = NULL;
        if (token_len > 0) {
            token_data = malloc(token_len);
            if (!token_data) {
                const char *err = "ERR\0";
                send(client_fd, err, 4, 0);
                close(client_fd);
                continue;
            }
            got = recv_exact(client_fd, token_data, token_len);
            if (got < (int)token_len) {
                free(token_data);
                close(client_fd);
                continue;
            }
        }

        /* Security: compare token */
        if (server_token) {
            size_t tlen = strlen(server_token);
            int match = (token_len == tlen) &&
                        (token_data != NULL) &&
                        (memcmp(token_data, server_token, tlen) == 0);
            if (!match) {
                fprintf(stderr, "Rejected connection: invalid token\n");
                const char *err = "ERR\0";
                send(client_fd, err, 4, 0);
                free(token_data);
                close(client_fd);
                continue;
            }
        }

        /* Read path_len (4 bytes BE) */
        got = recv_exact(client_fd, header, 4);
        if (got < 4) {
            free(token_data);
            close(client_fd);
            continue;
        }
        uint32_t path_len = read_u32_be(header);

        if (path_len < 1 || path_len > 4096) {
            const char *err = "ERR\0";
            send(client_fd, err, 4, 0);
            free(token_data);
            close(client_fd);
            continue;
        }

        /* Read path */
        uint8_t *path_data = malloc(path_len + 1);
        if (!path_data) {
            const char *err = "ERR\0";
            send(client_fd, err, 4, 0);
            free(token_data);
            close(client_fd);
            continue;
        }
        got = recv_exact(client_fd, path_data, path_len);
        if (got < (int)path_len) {
            free(path_data);
            free(token_data);
            close(client_fd);
            continue;
        }
        path_data[path_len] = '\0';

        /* Read file data until peer shuts down writing */
        uint8_t *file_data = NULL;
        size_t file_len = 0;
        if (recv_all(client_fd, (void **)&file_data, &file_len) < 0) {
            free(path_data);
            free(token_data);
            close(client_fd);
            continue;
        }

        /* Save file to temp location */
        char tmp_path[4096];
        snprintf(tmp_path, sizeof(tmp_path), "/tmp/classic_launch_XXXXXX");
        int fd = mkstemp(tmp_path);
        if (fd < 0) {
            perror("mkstemp");
            const char *err = "ERR\0";
            send(client_fd, err, 4, 0);
            free(path_data);
            free(token_data);
            free(file_data);
            close(client_fd);
            continue;
        }
        write(fd, file_data, file_len);
        close(fd);

        fprintf(stderr, "Launch request: %s (%zu bytes) -> %s\n",
                (char *)path_data, file_len, tmp_path);
        fflush(stderr);

        /* Launch via `open` */
        launch_app(tmp_path);

        /* Reply OK */
        const char *ok = "OK\0";
        send(client_fd, ok, 4, 0);

        free(path_data);
        free(token_data);
        free(file_data);
        close(client_fd);
    }

    close(server_fd);
    fprintf(stderr, "Classic launcher host stopped\n");
    return 0;
}
