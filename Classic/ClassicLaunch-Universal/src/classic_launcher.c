/*
 * classic_launcher.c — Launch a Classic Mac app via any supported backend.
 *
 * Usage: classic_launcher <path-to-classic-app>
 *        classic-launcher <path-to-.classic-proxy>
 *
 * Called by ls_interpose after fork(). Spawns the emulator backend to run
 * the app, waits for it to finish, then exits. The parent (ls_interpose)
 * has already returned to Finder, so Finder doesn't wait.
 *
 * Backend selection (via CLASSIC_BACKEND env var):
 *   "classetta"   — Python macrt (68K + PPC emulation)
 *   "systemless"  — Rust HLE (native PPC slice on PPC hosts)
 *   "host"        — connect to CLASSIC_BACKEND_HOST:PORT (remote emulator)
 *   "sheepshaver" — launch via SheepShaver (copy app to shared folder, open SS)
 *   auto          — prefer systemless if available, else classetta, else sheepshaver
 *
 * Desktopless mode (via CLASSIC_DESKTOPLESS=1):
 *   Runs the emulator without a GUI window.
 *
 * Built with stock Leopard/Xcode tools (gcc, no C++ required).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <spawn.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>

#define CLASSIC_PYTHON   "/opt/homebrew/opt/python@3.14/bin/python3.14"
#define CLASSIC_MODULE   "macrt"
#define SYSTEMLESS_BIN   "/opt/homebrew/bin/systemless"
#define SHEEPSHAVER_APP    "/Applications/Emulation/Apple/Macintosh/SheepShaver/SheepShaver.app"
#define SHEEPSHAVER_SHARED "/Users/Shared"
#define DEFAULT_HOST       "127.0.0.1"
#define DEFAULT_PORT       19842

/* Backend function type: returns 0 on success, -1 on failure */
typedef int (*backend_run_fn)(const char *app_path, int desktopless);

static int backend_available(const char *bin) {
    return access(bin, X_OK) == 0;
}

/* ----- Classetta backend ----- */

static int run_classetta(const char *app_path, int desktopless) {
    /* Build argv: python3.14 -m macrt [--headless] --model ppc --single <app> [extra args]
       If CLASSIC_LAUNCHER_ARGS contains --model, don't add --model ppc (user override). */
    const char *argv[16];
    int argc = 0;
    argv[argc++] = CLASSIC_PYTHON;
    argv[argc++] = "-m";
    argv[argc++] = CLASSIC_MODULE;

    const char *extra_args = getenv("CLASSIC_LAUNCHER_ARGS");
    int user_model = 0;
    if (extra_args) {
        char *tmp = strdup(extra_args);
        if (tmp) {
            char *token = strtok(tmp, " \t");
            while (token) {
                if (strcmp(token, "--model") == 0) user_model = 1;
                token = strtok(NULL, " \t");
            }
            free(tmp);
        }
    }

    if (!user_model) {
        argv[argc++] = "--model";
        argv[argc++] = "ppc";
    }

    if (desktopless) {
        argv[argc++] = "--headless";
    }
    argv[argc++] = "--single";
    argv[argc++] = app_path;

    if (extra_args) {
        char *extra_copy = strdup(extra_args);
        if (extra_copy) {
            char *token = strtok(extra_copy, " \t");
            while (token) {
                argv[argc++] = token;
                token = strtok(NULL, " \t");
            }
            free(extra_copy);
        }
    }

    argv[argc] = NULL;

    pid_t pid;
    int status = posix_spawn(&pid, CLASSIC_PYTHON, NULL, NULL,
                             (char * const *)argv, NULL);
    if (status != 0) {
        fprintf(stderr, "classic_launcher: posix_spawn classetta failed: %d\n", status);
        return -1;
    }
    waitpid(pid, &status, 0);
    return WEXITSTATUS(status);
}

/* ----- Systemless backend ----- */

static int run_systemless(const char *app_path, int desktopless) {
    /* Build argv: systemless [--headless] <app> */
    const char *argv[6];
    int argc = 0;
    argv[argc++] = SYSTEMLESS_BIN;
    if (desktopless) {
        argv[argc++] = "--headless";
    }
    argv[argc++] = app_path;
    argv[argc] = NULL;

    pid_t pid;
    int status = posix_spawn(&pid, SYSTEMLESS_BIN, NULL, NULL,
                             (char * const *)argv, NULL);
    if (status != 0) {
        fprintf(stderr, "classic_launcher: posix_spawn systemless failed: %d\n", status);
        return -1;
    }
    waitpid(pid, &status, 0);
    return WEXITSTATUS(status);
}

/* ----- SheepShaver backend ----- */

static int run_sheepshaver(const char *app_path, int desktopless) {
    (void)desktopless;  /* SheepShaver is inherently a GUI application */

    /* Get the app's filename */
    const char *app_name = strrchr(app_path, '/');
    app_name = app_name ? app_name + 1 : app_path;

    /* Destination in SheepShaver's shared folder (extfs) */
    char dest_path[4096];
    snprintf(dest_path, sizeof(dest_path), "%s/%s", SHEEPSHAVER_SHARED, app_name);

    /* Copy the app to SheepShaver's shared folder so it's visible inside */
    FILE *src = fopen(app_path, "rb");
    if (!src) {
        fprintf(stderr, "classic_launcher: cannot open %s\n", app_path);
        return -1;
    }
    fseek(src, 0, SEEK_END);
    long file_size = ftell(src);
    fseek(src, 0, SEEK_SET);
    char *file_data = malloc(file_size > 0 ? file_size : 1);
    if (!file_data) {
        fclose(src);
        fprintf(stderr, "classic_launcher: out of memory\n");
        return -1;
    }
    fread(file_data, 1, file_size, src);
    fclose(src);

    FILE *dst = fopen(dest_path, "wb");
    if (!dst) {
        fprintf(stderr, "classic_launcher: cannot write to %s\n", dest_path);
        free(file_data);
        return -1;
    }
    fwrite(file_data, 1, file_size, dst);
    fclose(dst);
    free(file_data);

    fprintf(stderr, "classic_launcher: copied %s to SheepShaver shared folder (%s)\n",
            app_name, dest_path);

    /* Launch SheepShaver.app */
    const char *argv[4];
    int argc = 0;
    argv[argc++] = "/usr/bin/open";
    argv[argc++] = SHEEPSHAVER_APP;
    argv[argc] = NULL;

    pid_t pid = fork();
    if (pid == 0) {
        /* Child */
        execv("/usr/bin/open", (char * const *)argv);
        _exit(127);
    } else if (pid < 0) {
        fprintf(stderr, "classic_launcher: fork failed\n");
        return -1;
    }

    /* Don't wait — SheepShaver runs independently */
    fprintf(stderr, "classic_launcher: launched SheepShaver (PID %d)\n", pid);
    return 0;
}

/* ----- Host (network) backend ----- */

static int run_host(const char *app_path, int desktopless) {
    (void)desktopless;  /* host backend is inherently desktopless (TCP) */

    const char *host = getenv("CLASSIC_BACKEND_HOST");
    const char *port_str = getenv("CLASSIC_BACKEND_PORT");
    const char *token = getenv("CLASSIC_BACKEND_TOKEN");
    if (!host) host = DEFAULT_HOST;
    if (!port_str) port_str = "19842";
    int port = atoi(port_str);

    /* Read the app file into memory */
    FILE *f = fopen(app_path, "rb");
    if (!f) {
        fprintf(stderr, "classic_launcher: cannot open %s\n", app_path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *file_data = malloc(file_size > 0 ? file_size : 1);
    if (!file_data) {
        fclose(f);
        fprintf(stderr, "classic_launcher: out of memory\n");
        return -1;
    }
    fread(file_data, 1, file_size, f);
    fclose(f);

    size_t token_len = token ? strlen(token) : 0;
    size_t path_len = strlen(app_path);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
        struct hostent *he = gethostbyname(host);
        if (!he) {
            free(file_data);
            fprintf(stderr, "classic_launcher: cannot resolve host %s\n", host);
            return -1;
        }
        memcpy(&addr.sin_addr, he->h_addr, he->h_length);
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        free(file_data);
        fprintf(stderr, "classic_launcher: socket() failed\n");
        return -1;
    }

    struct timeval tv = {10, 0};
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        free(file_data);
        close(sock);
        fprintf(stderr, "classic_launcher: connect to %s:%d failed\n", host, port);
        return -1;
    }

    /* Protocol: token_len(4) + token + path_len(4) + path + file_data */
    uint32_t token_len_net = htonl((uint32_t)token_len);
    uint32_t path_len_net = htonl((uint32_t)path_len);
    size_t total = 4 + token_len + 4 + path_len + file_size;
    char *buffer = malloc(total);
    if (!buffer) {
        free(file_data);
        close(sock);
        fprintf(stderr, "classic_launcher: out of memory\n");
        return -1;
    }

    size_t off = 0;
    memcpy(buffer + off, &token_len_net, 4); off += 4;
    if (token_len > 0) {
        memcpy(buffer + off, token, token_len); off += token_len;
    }
    memcpy(buffer + off, &path_len_net, 4); off += 4;
    memcpy(buffer + off, app_path, path_len); off += path_len;
    memcpy(buffer + off, file_data, file_size); off += file_size;

    ssize_t sent = send(sock, buffer, total, 0);
    free(buffer);
    free(file_data);

    if (sent != (ssize_t)total) {
        fprintf(stderr, "classic_launcher: send() failed (%zd of %zu bytes)\n", sent, total);
        close(sock);
        return -1;
    }

    /* Signal end of file data */
    shutdown(sock, SHUT_WR);

    /* Wait for response (OK or ERR) */
    char resp[8] = {0};
    ssize_t got = recv(sock, resp, sizeof(resp) - 1, 0);
    close(sock);

    if (got > 0 && memcmp(resp, "OK", 2) == 0) {
        return 0;
    }
    fprintf(stderr, "classic_launcher: host rejected launch request\n");
    return -1;
}

/* ----- Backend table ----- */

typedef struct {
    const char *name;
    backend_run_fn run;
    int available;  /* 1 if this backend can be used on this machine */
} backend_t;

static backend_t backends[] = {
    { "classetta",   run_classetta,   0 },
    { "systemless",  run_systemless,  0 },
    { "sheepshaver", run_sheepshaver, 0 },
    { "host",        run_host,        1 },   /* host always available if network works */
};

#define NUM_BACKENDS (sizeof(backends) / sizeof(backends[0]))

static backend_t *find_backend(const char *name) {
    size_t i;
    for (i = 0; i < NUM_BACKENDS; i++) {
        if (strcmp(backends[i].name, name) == 0) {
            return &backends[i];
        }
    }
    return NULL;
}

/* ----- .classic proxy file parsing ----- */

#define CLASSIC_EXT ".classic"

/* Extract the value of a <key>NAME</key>...</string>VALUE</string> pair
   from a plist XML file. Returns a malloc'd string (caller frees) or NULL. */
static char *plist_string_value(const char *path, const char *key) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;

    /* Read entire file */
    fseek(f, 0, SEEK_END);
    long flen = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = malloc(flen + 1);
    if (!data) { fclose(f); return NULL; }
    fread(data, 1, flen, f);
    fclose(f);
    data[flen] = '\0';

    /* Search for <key>KEY</key> followed by <string>VALUE</string> */
    char key_tag[256];
    snprintf(key_tag, sizeof(key_tag), "<key>%s</key>", key);

    char *key_pos = strstr(data, key_tag);
    if (!key_pos) { free(data); return NULL; }

    char *str_tag = strstr(key_pos, "<string>");
    if (!str_tag) { free(data); return NULL; }
    str_tag += 8; /* skip "<string>" */
    char *end_tag = strstr(str_tag, "</string>");
    if (!end_tag) { free(data); return NULL; }

    size_t val_len = end_tag - str_tag;
    char *value = malloc(val_len + 1);
    if (!value) { free(data); return NULL; }
    memcpy(value, str_tag, val_len);
    value[val_len] = '\0';

    free(data);
    return value;
}

/* Resolve the app path. If the given path ends with .classic,
   read the plist proxy file to find the real application path. */
static int resolve_app_path(const char *input_path, char *out_path, size_t out_size) {
    size_t in_len = strlen(input_path);
    if (in_len >= strlen(CLASSIC_EXT) &&
        strcmp(input_path + in_len - strlen(CLASSIC_EXT), CLASSIC_EXT) == 0) {
        /* It's a .classic proxy file — read the original path from it */
        char *app_path = plist_string_value(input_path, "originalPath");
        if (!app_path) {
            fprintf(stderr, "classic_launcher: cannot read app path from %s\n", input_path);
            return -1;
        }
        strncpy(out_path, app_path, out_size - 1);
        out_path[out_size - 1] = '\0';
        free(app_path);
        return 0;
    } else {
        /* Regular application path — resolve to absolute */
        if (realpath(input_path, out_path) == NULL) {
            fprintf(stderr, "classic_launcher: cannot resolve path: %s\n", input_path);
            return -1;
        }
        return 0;
    }
}

/* ----- Proxy creation & scanning ----- */

/* Check if a path is a Classic app bundle (ends with .app) */
static int is_classic_app(const char *path) {
    size_t len = strlen(path);
    if (len > 4 && strcmp(path + len - 4, ".app") == 0)
        return 1;
    return 0;
}

/* Create a .classic proxy file for a Classic app */
static int create_proxy(const char *app_path, const char *proxy_path) {
    FILE *f = fopen(app_path, "rb");
    if (!f) {
        fprintf(stderr, "classic_launcher: cannot open %s\n", app_path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *file_data = malloc(file_size > 0 ? file_size : 1);
    if (!file_data) {
        fclose(f);
        fprintf(stderr, "classic_launcher: out of memory\n");
        return -1;
    }
    fread(file_data, 1, file_size, f);
    fclose(f);

    FILE *pf = fopen(proxy_path, "wb");
    if (!pf) {
        fprintf(stderr, "classic_launcher: cannot write %s\n", proxy_path);
        free(file_data);
        return -1;
    }

    fprintf(pf, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    fprintf(pf, "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n");
    fprintf(pf, "<plist version=\"1.0\">\n");
    fprintf(pf, "<dict>\n");
    fprintf(pf, "    <key>ClassicLaunchProxy</key>\n");
    fprintf(pf, "    <true/>\n");
    fprintf(pf, "    <key>ClassicAppPath</key>\n");
    fprintf(pf, "    <string>%s</string>\n", app_path);
    fprintf(pf, "    <key>Launcher</key>\n");
    fprintf(pf, "    <string>/usr/bin/classic-launcher</string>\n");
    fprintf(pf, "</dict>\n");
    fprintf(pf, "</plist>\n");
    fclose(pf);

    fprintf(stderr, "classic_launcher: created proxy %s -> %s\n", proxy_path, app_path);
    return 0;
}

/* Scan a directory for Classic applications (.app bundles) and create proxies */
static int scan_directory(const char *dir_path) {
    DIR *d = opendir(dir_path);
    if (!d) {
        fprintf(stderr, "classic_launcher: cannot open directory %s\n", dir_path);
        return -1;
    }

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        char path[4096];
        snprintf(path, sizeof(path), "%s/%s", dir_path, entry->d_name);

        if (is_classic_app(path)) {
            char proxy_path[4096];
            snprintf(proxy_path, sizeof(proxy_path), "%s.classic", path);
            if (create_proxy(path, proxy_path) == 0) {
                count++;
                fprintf(stderr, "Created proxy: %s\n", proxy_path);
            }
        }
    }

    closedir(d);
    return count;
}

int main(int argc, char *argv[])
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <path-to-classic-app>\n", argv[0]);
        return 1;
    }

    /* Resolve the app path to absolute, following .classic proxy files */
    char abs_path[4096];
    if (resolve_app_path(argv[1], abs_path, sizeof(abs_path)) != 0) {
        return 1;
    }

    /* Detect desktopless mode */
    int desktopless = 0;
    const char *dl = getenv("CLASSIC_DESKTOPLESS");
    if (dl && (strcmp(dl, "1") == 0 || strcmp(dl, "true") == 0 ||
               strcmp(dl, "yes") == 0 || strcmp(dl, "on") == 0)) {
        desktopless = 1;
    }

    /* Probe backend availability */
    backends[0].available = backend_available(CLASSIC_PYTHON);
    backends[1].available = backend_available(SYSTEMLESS_BIN);
    backends[2].available = backend_available(SHEEPSHAVER_APP);

    const char *backend_name = getenv("CLASSIC_BACKEND");
    backend_t *chosen = NULL;

    if (backend_name) {
        if (strcmp(backend_name, "auto") == 0) {
            chosen = NULL;  /* fall through to auto-select */
        } else {
            chosen = find_backend(backend_name);
            if (!chosen) {
                fprintf(stderr, "classic_launcher: unknown backend '%s'\n", backend_name);
                fprintf(stderr, "  available backends: classetta, systemless, sheepshaver, host\n");
                return 1;
            }
            if (!chosen->available && strcmp(backend_name, "host") != 0) {
                fprintf(stderr, "classic_launcher: backend '%s' is not available on this machine\n", backend_name);
                return 1;
            }
        }
    }

    /* Auto-select: prefer systemless (native PPC on PPC hosts), else classetta,
       else sheepshaver, else host */
    if (!chosen) {
        if (backends[1].available) {
            chosen = &backends[1];  /* systemless */
        } else if (backends[0].available) {
            chosen = &backends[0];  /* classetta */
        } else if (backends[2].available) {
            chosen = &backends[2];  /* sheepshaver */
        } else {
            chosen = &backends[3];  /* host (fallback) */
        }
    }

    fprintf(stderr, "classic_launcher: launching %s via %s backend%s\n",
            abs_path, chosen->name, desktopless ? " (desktopless)" : "");

    int rc = chosen->run(abs_path, desktopless);
    return rc != 0 ? 1 : 0;
}
