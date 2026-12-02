#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_CONFIG "/data/adb/modules/echo_mute_button/echo_btn.conf"
#define MAX_URL 512

typedef struct {
    char mute_press[MAX_URL];
    char mute_double_press[MAX_URL];
    char volume_up[MAX_URL];
    char volume_up_double_press[MAX_URL];
    char volume_up_hold[MAX_URL];
    char volume_down[MAX_URL];
    char volume_down_double_press[MAX_URL];
    char volume_down_hold[MAX_URL];
    char mic_muted[MAX_URL];
    char mic_unmuted[MAX_URL];
    char camera_closed[MAX_URL];
    char camera_open[MAX_URL];
    int double_press_ms;
    int long_press_ms;
} Config;

typedef struct {
    int down;
    int hold_fired;
    long long down_ms;
    long long last_press_ms;
} KeyState;

static Config g_cfg;
static volatile sig_atomic_t g_reload = 0;

static void on_sighup(int sig) {
    (void)sig;
    g_reload = 1;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
    return s;
}

static void load_config(const char *path) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.double_press_ms = 600;
    g_cfg.long_press_ms = 800;

    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char *p = trim(line);
        if (*p == '\0' || *p == '#') continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(p);
        char *val = trim(eq + 1);
        if (*val == '\0') continue;

        if (strcmp(key, "webhook_mute_press") == 0) snprintf(g_cfg.mute_press, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_mute_double_press") == 0) snprintf(g_cfg.mute_double_press, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_up") == 0) snprintf(g_cfg.volume_up, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_up_double_press") == 0) snprintf(g_cfg.volume_up_double_press, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_up_hold") == 0) snprintf(g_cfg.volume_up_hold, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_down") == 0) snprintf(g_cfg.volume_down, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_down_double_press") == 0) snprintf(g_cfg.volume_down_double_press, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_volume_down_hold") == 0) snprintf(g_cfg.volume_down_hold, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_mic_muted") == 0) snprintf(g_cfg.mic_muted, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_mic_unmuted") == 0) snprintf(g_cfg.mic_unmuted, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_camera_closed") == 0) snprintf(g_cfg.camera_closed, MAX_URL, "%s", val);
        else if (strcmp(key, "webhook_camera_open") == 0) snprintf(g_cfg.camera_open, MAX_URL, "%s", val);
        else if (strcmp(key, "double_press_ms") == 0) {
            int v = atoi(val);
            if (v > 0) g_cfg.double_press_ms = v;
        } else if (strcmp(key, "long_press_ms") == 0) {
            int v = atoi(val);
            if (v > 0) g_cfg.long_press_ms = v;
        }
    }
    fclose(f);
}

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void post_webhook(const char *url) {
    if (!url || url[0] == '\0') return;
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, 0);
            dup2(devnull, 1);
            dup2(devnull, 2);
            close(devnull);
        }
        execl("/system/bin/curl", "curl", "-s", "-m", "3", "-X", "POST", url, (char *)NULL);
        _exit(127);
    }
}

static int open_input_by_name(const char *target) {
    DIR *d = opendir("/dev/input");
    if (!d) return -1;
    struct dirent *de;
    char path[256], name[128];
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        memset(name, 0, sizeof(name));
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0) {
            if (strcmp(name, target) == 0) {
                closedir(d);
                return fd;
            }
        }
        close(fd);
    }
    closedir(d);
    return -1;
}

static int get_switch_state(int fd, int sw_code) {
    unsigned char sw_bits[(SW_MAX + 7) / 8];
    memset(sw_bits, 0, sizeof(sw_bits));
    if (ioctl(fd, EVIOCGSW(sizeof(sw_bits)), sw_bits) < 0) return -1;
    return (sw_bits[sw_code / 8] >> (sw_code % 8)) & 1;
}

static void sync_initial_states(int fd_state, int fd_keys) {
    if (fd_state >= 0) {
        int s = get_switch_state(fd_state, 0x0e);
        if (s == 1) post_webhook(g_cfg.mic_muted);
        else if (s == 0) post_webhook(g_cfg.mic_unmuted);
    }
    if (fd_keys >= 0) {
        int c = get_switch_state(fd_keys, SW_CAMERA_LENS_COVER);
        if (c == 1) post_webhook(g_cfg.camera_closed);
        else if (c == 0) post_webhook(g_cfg.camera_open);
    }
}

static void fire_press_and_double(KeyState *ks, long long now, const char *url_press, const char *url_double) {
    post_webhook(url_press);
    if (ks->last_press_ms > 0 && (now - ks->last_press_ms) <= g_cfg.double_press_ms) {
        post_webhook(url_double);
        ks->last_press_ms = 0;
    } else {
        ks->last_press_ms = now;
    }
}

static void handle_key(KeyState *ks, int value, long long now,
                       const char *url_press, const char *url_double, const char *url_hold) {
    if (value == 1) {
        if (url_hold && url_hold[0]) {
            ks->down = 1;
            ks->hold_fired = 0;
            ks->down_ms = now;
        } else {
            fire_press_and_double(ks, now, url_press, url_double);
        }
    } else if (value == 0) {
        if (ks->down && !ks->hold_fired) {
            fire_press_and_double(ks, now, url_press, url_double);
        }
        ks->down = 0;
    }
}

int main(int argc, char **argv) {
    const char *cfg_path = (argc > 1) ? argv[1] : DEFAULT_CONFIG;
    signal(SIGCHLD, SIG_IGN);
    signal(SIGHUP, on_sighup);

    load_config(cfg_path);

    int fd_state = -1, fd_priv = -1, fd_keys = -1;
    for (int i = 0; i < 30; i++) {
        if (fd_state < 0) fd_state = open_input_by_name("gpio-privacy-state");
        if (fd_priv < 0)  fd_priv  = open_input_by_name("gpio-privacy-button");
        if (fd_keys < 0)  fd_keys  = open_input_by_name("gpio-keys");
        if (fd_state >= 0 && fd_priv >= 0 && fd_keys >= 0) break;
        sleep(1);
    }

    sync_initial_states(fd_state, fd_keys);

    struct pollfd pfds[3];
    int nfds = 0;
    int idx_state = -1, idx_priv = -1, idx_keys = -1;
    if (fd_state >= 0) { idx_state = nfds; pfds[nfds].fd = fd_state; pfds[nfds].events = POLLIN; nfds++; }
    if (fd_priv >= 0)  { idx_priv  = nfds; pfds[nfds].fd = fd_priv;  pfds[nfds].events = POLLIN; nfds++; }
    if (fd_keys >= 0)  { idx_keys  = nfds; pfds[nfds].fd = fd_keys;  pfds[nfds].events = POLLIN; nfds++; }
    if (nfds == 0) return 1;

    KeyState mute_ks = {0, 0, 0, 0};
    KeyState vol_up = {0, 0, 0, 0};
    KeyState vol_dn = {0, 0, 0, 0};
    struct input_event ev;

    while (1) {
        if (g_reload) {
            g_reload = 0;
            load_config(cfg_path);
            sync_initial_states(fd_state, fd_keys);
        }

        int timeout = -1;
        if ((vol_up.down && !vol_up.hold_fired && g_cfg.volume_up_hold[0]) ||
            (vol_dn.down && !vol_dn.hold_fired && g_cfg.volume_down_hold[0])) {
            timeout = 50;
        }

        int r = poll(pfds, nfds, timeout);
        long long now = now_ms();

        if (vol_up.down && !vol_up.hold_fired && g_cfg.volume_up_hold[0] &&
            (now - vol_up.down_ms) >= g_cfg.long_press_ms) {
            vol_up.hold_fired = 1;
            post_webhook(g_cfg.volume_up_hold);
        }
        if (vol_dn.down && !vol_dn.hold_fired && g_cfg.volume_down_hold[0] &&
            (now - vol_dn.down_ms) >= g_cfg.long_press_ms) {
            vol_dn.hold_fired = 1;
            post_webhook(g_cfg.volume_down_hold);
        }

        if (r <= 0) continue;

        if (idx_state >= 0 && (pfds[idx_state].revents & POLLIN)) {
            while (read(fd_state, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_SW && ev.code == 0x0e) {
                    post_webhook(ev.value ? g_cfg.mic_muted : g_cfg.mic_unmuted);
                }
            }
        }

        if (idx_priv >= 0 && (pfds[idx_priv].revents & POLLIN)) {
            while (read(fd_priv, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_KEY && ev.code == KEY_POWER && ev.value == 1) {
                    fire_press_and_double(&mute_ks, now, g_cfg.mute_press, g_cfg.mute_double_press);
                }
            }
        }

        if (idx_keys >= 0 && (pfds[idx_keys].revents & POLLIN)) {
            while (read(fd_keys, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_KEY) {
                    if (ev.code == KEY_VOLUMEUP) {
                        handle_key(&vol_up, ev.value, now,
                                   g_cfg.volume_up, g_cfg.volume_up_double_press, g_cfg.volume_up_hold);
                    } else if (ev.code == KEY_VOLUMEDOWN) {
                        handle_key(&vol_dn, ev.value, now,
                                   g_cfg.volume_down, g_cfg.volume_down_double_press, g_cfg.volume_down_hold);
                    }
                } else if (ev.type == EV_SW && ev.code == SW_CAMERA_LENS_COVER) {
                    post_webhook(ev.value ? g_cfg.camera_closed : g_cfg.camera_open);
                }
            }
        }
    }
    return 0;
}
