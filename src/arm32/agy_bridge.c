/*
 * agy_bridge.c — Native Termux ARMv7 (32-bit, Android 7.0+ / API 24+) Antigravity CLI TUI Bridge.
 *
 * Because Google distributes Antigravity CLI strictly as a closed-source 64-bit binary (amd64/arm64)
 * and 32-bit ARMv7 kernels cannot execute 64-bit ELF binaries (nor host qemu-user-aarch64), this
 * lightweight native ARMv7 C binary (< 30 KB, < 5 MB RAM) runs inside Termux on legacy Android 7.1.1
 * 32-bit tablets and launches the real interactive Antigravity CLI TUI over an SSH PTY connection
 * to any 64-bit host running `agy` (such as a Samsung Note 9 Android 10, Android 16 tablet, Linux PC,
 * or VPS).
 *
 * Commands:
 *   agy --bridge-setup             Interactive setup wizard for remote 64-bit host
 *   agy --bridge-status            Check config, SSH connectivity, and remote agy version
 *   agy --bridge-sync push [dir]   Push local Termux folder to remote workspace via rsync
 *   agy --bridge-sync pull [dir]   Pull remote workspace back to local Termux folder via rsync
 *   agy --bridge-help              Show bridge usage
 *   agy [args...]                  Launch the real Antigravity CLI TUI (or CLI command) over SSH PTY
 */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#ifndef AGY_TERMUX_VERSION
#define AGY_TERMUX_VERSION "1.5.18"
#endif

#define DEFAULT_TERMUX_PREFIX "/data/data/com.termux/files/usr"
#define MAX_FIELD 256

struct bridge_config {
    char host[MAX_FIELD];
    char user[MAX_FIELD];
    char port[32];
    char remote_agy[MAX_FIELD];
    char remote_dir[PATH_MAX];
    char identity[PATH_MAX];
    int use_tmux;
};

static void trim_newline(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
}

static void config_defaults(struct bridge_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->port, sizeof(cfg->port), "8022");
    snprintf(cfg->remote_agy, sizeof(cfg->remote_agy), "agy");
    cfg->use_tmux = 0;
}

static int get_config_paths(char *dir_out, size_t dir_len, char *file_out, size_t file_len) {
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        return 0;
    }
    int n1 = snprintf(dir_out, dir_len, "%s/.config/agy-termux", home);
    int n2 = snprintf(file_out, file_len, "%s/.config/agy-termux/bridge.conf", home);
    return n1 > 0 && (size_t)n1 < dir_len && n2 > 0 && (size_t)n2 < file_len;
}

static void ensure_dir_recursive(const char *path) {
    char tmp[PATH_MAX];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return;
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            (void)mkdir(tmp, 0700);
            *p = '/';
        }
    }
    (void)mkdir(tmp, 0700);
}

static int load_config(struct bridge_config *cfg) {
    config_defaults(cfg);
    char dir[PATH_MAX], file[PATH_MAX];
    if (!get_config_paths(dir, sizeof(dir), file, sizeof(file))) {
        return 0;
    }
    FILE *fp = fopen(file, "r");
    if (fp == NULL) {
        return 0;
    }
    char line[PATH_MAX + 64];
    while (fgets(line, sizeof(line), fp) != NULL) {
        trim_newline(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (eq == NULL) continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;
        if (strcmp(k, "HOST") == 0) snprintf(cfg->host, sizeof(cfg->host), "%s", v);
        else if (strcmp(k, "USER") == 0) snprintf(cfg->user, sizeof(cfg->user), "%s", v);
        else if (strcmp(k, "PORT") == 0) snprintf(cfg->port, sizeof(cfg->port), "%s", v);
        else if (strcmp(k, "REMOTE_AGY") == 0) snprintf(cfg->remote_agy, sizeof(cfg->remote_agy), "%s", v);
        else if (strcmp(k, "REMOTE_DIR") == 0) snprintf(cfg->remote_dir, sizeof(cfg->remote_dir), "%s", v);
        else if (strcmp(k, "IDENTITY") == 0) snprintf(cfg->identity, sizeof(cfg->identity), "%s", v);
        else if (strcmp(k, "USE_TMUX") == 0) cfg->use_tmux = (strcmp(v, "1") == 0 || strcmp(v, "true") == 0);
    }
    fclose(fp);
    return cfg->host[0] != '\0';
}

static int save_config(const struct bridge_config *cfg) {
    char dir[PATH_MAX], file[PATH_MAX];
    if (!get_config_paths(dir, sizeof(dir), file, sizeof(file))) {
        return 0;
    }
    ensure_dir_recursive(dir);
    FILE *fp = fopen(file, "w");
    if (fp == NULL) {
        perror("[agy-arm32] failed to write config");
        return 0;
    }
    fprintf(fp, "# Antigravity CLI Termux ARMv7 (32-bit) Native TUI Bridge Config\n");
    fprintf(fp, "HOST=%s\n", cfg->host);
    fprintf(fp, "USER=%s\n", cfg->user);
    fprintf(fp, "PORT=%s\n", cfg->port);
    fprintf(fp, "REMOTE_AGY=%s\n", cfg->remote_agy);
    fprintf(fp, "REMOTE_DIR=%s\n", cfg->remote_dir);
    fprintf(fp, "IDENTITY=%s\n", cfg->identity);
    fprintf(fp, "USE_TMUX=%d\n", cfg->use_tmux);
    fclose(fp);
    (void)chmod(file, 0600);
    return 1;
}

static void prompt_field(const char *label, char *buf, size_t buf_len, const char *def) {
    if (def != NULL && def[0] != '\0') {
        printf("%s [%s]: ", label, def);
    } else {
        printf("%s: ", label);
    }
    fflush(stdout);
    char in[PATH_MAX];
    if (fgets(in, sizeof(in), stdin) == NULL) {
        return;
    }
    trim_newline(in);
    if (in[0] != '\0') {
        snprintf(buf, buf_len, "%s", in);
    } else if (def != NULL) {
        snprintf(buf, buf_len, "%s", def);
    }
}

static int run_setup(void) {
    struct bridge_config cfg;
    load_config(&cfg);

    printf("============================================================\n");
    printf(" Antigravity CLI — Termux ARMv7 (32-bit) Native TUI Bridge\n");
    printf("============================================================\n");
    printf("Google distributes `agy` as a 64-bit-only closed-source binary.\n");
    printf("This native ARMv7 client launches the full interactive `agy` TUI\n");
    printf("from your 64-bit host (e.g. Samsung Note 9 Android 10, Android 16\n");
    printf("tablet, Linux PC, or VPS) directly inside Termux.\n\n");

    prompt_field("Remote 64-bit Host IP or Tailscale name", cfg.host, sizeof(cfg.host), cfg.host);
    if (cfg.host[0] == '\0') {
        fprintf(stderr, "[agy-arm32] Error: HOST is required.\n");
        return 1;
    }
    prompt_field("SSH Username (empty = default)", cfg.user, sizeof(cfg.user), cfg.user);
    prompt_field("SSH Port (8022 for Termux sshd, 22 for Linux)", cfg.port, sizeof(cfg.port),
                 cfg.port[0] ? cfg.port : "8022");
    prompt_field("Remote `agy` binary path", cfg.remote_agy, sizeof(cfg.remote_agy),
                 cfg.remote_agy[0] ? cfg.remote_agy : "agy");
    prompt_field("Default remote project directory (optional)", cfg.remote_dir, sizeof(cfg.remote_dir),
                 cfg.remote_dir);
    prompt_field("SSH private key path (optional, e.g. ~/.ssh/id_ed25519)", cfg.identity, sizeof(cfg.identity),
                 cfg.identity);

    char tmux_ans[16];
    snprintf(tmux_ans, sizeof(tmux_ans), "%s", cfg.use_tmux ? "y" : "n");
    prompt_field("Keep session alive with remote tmux? (y/n)", tmux_ans, sizeof(tmux_ans), tmux_ans);
    cfg.use_tmux = (tmux_ans[0] == 'y' || tmux_ans[0] == 'Y' || tmux_ans[0] == '1');

    if (!save_config(&cfg)) {
        return 1;
    }

    char dir[PATH_MAX], file[PATH_MAX];
    get_config_paths(dir, sizeof(dir), file, sizeof(file));
    printf("\n[OK] Saved configuration to %s\n", file);
    printf("\nNext steps:\n");
    printf("  1. On your 64-bit host (Note 9 / PC), ensure SSH is running (Termux: `sshd`).\n");
    if (cfg.user[0] != '\0') {
        printf("  2. Copy your SSH key for passwordless login:\n");
        printf("     ssh-keygen -t ed25519 && ssh-copy-id -p %s %s@%s\n", cfg.port, cfg.user, cfg.host);
    } else {
        printf("  2. Copy your SSH key for passwordless login:\n");
        printf("     ssh-keygen -t ed25519 && ssh-copy-id -p %s %s\n", cfg.port, cfg.host);
    }
    printf("  3. Test with `agy --bridge-status`, then launch the full TUI with `agy`!\n");
    return 0;
}

static void print_help(void) {
    printf("agy-cli-termux (arm / armv7a native TUI bridge) v%s\n\n", AGY_TERMUX_VERSION);
    printf("Usage:\n");
    printf("  agy [agy flags/subcommands...]       Launch Antigravity CLI TUI on configured 64-bit host\n");
    printf("  agy --bridge-setup                   Configure 64-bit host (Note 9 / Android 16 / Linux PC)\n");
    printf("  agy --bridge-status                  Verify config, SSH connection, and remote agy version\n");
    printf("  agy --bridge-sync push [local_dir]   Push local Termux project to remote host (rsync)\n");
    printf("  agy --bridge-sync pull [local_dir]   Pull remote workspace to local Termux folder (rsync)\n");
    printf("  agy --bridge-help                    Show this help message\n\n");
    printf("Environment overrides:\n");
    printf("  AGY_BRIDGE_HOST, AGY_BRIDGE_USER, AGY_BRIDGE_PORT, AGY_BRIDGE_DIR, AGY_BRIDGE_TMUX=1\n");
}

static void apply_env_overrides(struct bridge_config *cfg) {
    const char *v;
    if ((v = getenv("AGY_BRIDGE_HOST")) != NULL && v[0]) snprintf(cfg->host, sizeof(cfg->host), "%s", v);
    if ((v = getenv("AGY_BRIDGE_USER")) != NULL && v[0]) snprintf(cfg->user, sizeof(cfg->user), "%s", v);
    if ((v = getenv("AGY_BRIDGE_PORT")) != NULL && v[0]) snprintf(cfg->port, sizeof(cfg->port), "%s", v);
    if ((v = getenv("AGY_BRIDGE_DIR")) != NULL && v[0]) snprintf(cfg->remote_dir, sizeof(cfg->remote_dir), "%s", v);
    if ((v = getenv("AGY_BRIDGE_TMUX")) != NULL && v[0]) cfg->use_tmux = (strcmp(v, "1") == 0 || strcmp(v, "true") == 0);
}

static void format_target(const struct bridge_config *cfg, char *out, size_t out_len) {
    if (cfg->user[0] != '\0') {
        snprintf(out, out_len, "%s@%s", cfg->user, cfg->host);
    } else {
        snprintf(out, out_len, "%s", cfg->host);
    }
}

/* Append POSIX single-quoted string into dst buffer. Returns 1 on success, 0 on overflow. */
static int append_sh_quote(char *dst, size_t dst_cap, size_t *pos, const char *arg) {
    if (*pos + 2 >= dst_cap) return 0;
    dst[(*pos)++] = '\'';
    for (const char *p = arg; *p != '\0'; p++) {
        if (*p == '\'') {
            if (*pos + 4 >= dst_cap) return 0;
            memcpy(dst + *pos, "'\\''", 4);
            *pos += 4;
        } else {
            if (*pos + 1 >= dst_cap) return 0;
            dst[(*pos)++] = *p;
        }
    }
    if (*pos + 2 >= dst_cap) return 0;
    dst[(*pos)++] = '\'';
    dst[*pos] = '\0';
    return 1;
}

static int append_raw(char *dst, size_t dst_cap, size_t *pos, const char *text) {
    size_t n = strlen(text);
    if (*pos + n >= dst_cap) return 0;
    memcpy(dst + *pos, text, n);
    *pos += n;
    dst[*pos] = '\0';
    return 1;
}

static const char *resolve_ssh_bin(char *buf, size_t buf_len) {
    const char *prefix = getenv("PREFIX");
    if (prefix == NULL || prefix[0] == '\0') prefix = DEFAULT_TERMUX_PREFIX;
    snprintf(buf, buf_len, "%s/bin/ssh", prefix);
    if (access(buf, X_OK) == 0) return buf;
    return "ssh";
}

static int run_sync(const struct bridge_config *cfg, const char *direction, const char *local_dir) {
    if (cfg->remote_dir[0] == '\0') {
        fprintf(stderr, "[agy-arm32] Error: REMOTE_DIR is not set. Run `agy --bridge-setup` or set AGY_BRIDGE_DIR.\n");
        return 1;
    }
    char target[MAX_FIELD * 2];
    format_target(cfg, target, sizeof(target));

    char ssh_cmd[PATH_MAX + 64];
    if (cfg->identity[0] != '\0') {
        snprintf(ssh_cmd, sizeof(ssh_cmd), "ssh -p %s -i %s", cfg->port, cfg->identity);
    } else {
        snprintf(ssh_cmd, sizeof(ssh_cmd), "ssh -p %s", cfg->port);
    }

    char src[PATH_MAX + MAX_FIELD * 2 + 16], dst[PATH_MAX + MAX_FIELD * 2 + 16];
    const char *ldir = (local_dir != NULL && local_dir[0] != '\0') ? local_dir : ".";
    if (strcmp(direction, "push") == 0) {
        snprintf(src, sizeof(src), "%s/", ldir);
        snprintf(dst, sizeof(dst), "%s:%s/", target, cfg->remote_dir);
    } else if (strcmp(direction, "pull") == 0) {
        snprintf(src, sizeof(src), "%s:%s/", target, cfg->remote_dir);
        snprintf(dst, sizeof(dst), "%s/", ldir);
    } else {
        fprintf(stderr, "Usage: agy --bridge-sync <push|pull> [local_dir]\n");
        return 1;
    }

    char *rsync_argv[] = {"rsync", "-az", "--info=progress2", "--exclude=.git", "-e", ssh_cmd, src, dst, NULL};
    execvp("rsync", rsync_argv);
    fprintf(stderr, "[agy-arm32] rsync failed (%s). Install with: pkg install rsync\n", strerror(errno));
    return 127;
}

static int run_status(const struct bridge_config *cfg) {
    struct utsname uts;
    printf("agy-cli-termux (arm / armv7a native bridge) v%s\n", AGY_TERMUX_VERSION);
    if (uname(&uts) == 0) {
        printf("  Local Device   : %s %s (%s)\n", uts.sysname, uts.release, uts.machine);
    }
    if (cfg->host[0] == '\0') {
        printf("  Bridge Status  : NOT CONFIGURED — run `agy --bridge-setup`\n");
        return 1;
    }
    char target[MAX_FIELD * 2];
    format_target(cfg, target, sizeof(target));
    printf("  Remote Host    : %s (port %s)\n", target, cfg->port);
    printf("  Remote Binary  : %s\n", cfg->remote_agy);
    printf("  Remote Dir     : %s\n", cfg->remote_dir[0] ? cfg->remote_dir : "(remote default)");
    printf("  tmux session   : %s\n", cfg->use_tmux ? "enabled" : "disabled");
    printf("  Checking remote agy...\n");
    fflush(stdout);

    char ssh_bin[PATH_MAX];
    const char *ssh = resolve_ssh_bin(ssh_bin, sizeof(ssh_bin));
    char remote_cmd[MAX_FIELD + 64];
    snprintf(remote_cmd, sizeof(remote_cmd),
             "export PATH=\"$HOME/.local/bin:$PREFIX/bin:$PATH\"; %s --version", cfg->remote_agy);

    char *argv_status[16];
    int idx = 0;
    argv_status[idx++] = (char *)ssh;
    argv_status[idx++] = "-p";
    argv_status[idx++] = (char *)cfg->port;
    argv_status[idx++] = "-o";
    argv_status[idx++] = "ConnectTimeout=5";
    argv_status[idx++] = "-o";
    argv_status[idx++] = "BatchMode=yes";
    if (cfg->identity[0] != '\0') {
        argv_status[idx++] = "-i";
        argv_status[idx++] = (char *)cfg->identity;
    }
    argv_status[idx++] = target;
    argv_status[idx++] = remote_cmd;
    argv_status[idx] = NULL;

    execvp(ssh, argv_status);
    fprintf(stderr, "[agy-arm32] ssh failed (%s). Install with: pkg install openssh\n", strerror(errno));
    return 127;
}

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (strcmp(argv[1], "--bridge-help") == 0) {
            print_help();
            return 0;
        }
        if (strcmp(argv[1], "--bridge-setup") == 0) {
            return run_setup();
        }
    }

    struct bridge_config cfg;
    int configured = load_config(&cfg);
    apply_env_overrides(&cfg);
    if (cfg.host[0] != '\0') configured = 1;

    if (argc >= 2 && strcmp(argv[1], "--bridge-status") == 0) {
        return run_status(&cfg);
    }
    if (argc >= 2 && strcmp(argv[1], "--bridge-sync") == 0) {
        if (!configured) {
            fprintf(stderr, "[agy-arm32] Bridge not configured. Run `agy --bridge-setup` first.\n");
            return 1;
        }
        if (argc < 3) {
            fprintf(stderr, "Usage: agy --bridge-sync <push|pull> [local_dir]\n");
            return 1;
        }
        return run_sync(&cfg, argv[2], argc >= 4 ? argv[3] : NULL);
    }

    if (!configured) {
        fprintf(stderr,
                "[agy-arm32] Antigravity CLI bridge is not configured yet.\n"
                "[agy-arm32] Run `agy --bridge-setup` to connect to your 64-bit host (Note 9 / PC / VPS).\n"
                "[agy-arm32] Or run `agy --bridge-help` for all options.\n");
        return 1;
    }

    /* Build remote command safely with proper POSIX shell quoting */
    char remote_cmd[16384];
    size_t pos = 0;
    remote_cmd[0] = '\0';

    const char *term = getenv("TERM");
    if (term == NULL || term[0] == '\0' || strcmp(term, "dumb") == 0) {
        term = "xterm-256color";
    }

    if (!append_raw(remote_cmd, sizeof(remote_cmd), &pos,
                    "export PATH=\"$HOME/.local/bin:$PREFIX/bin:$PATH\" COLORTERM=truecolor TERM=") ||
        !append_sh_quote(remote_cmd, sizeof(remote_cmd), &pos, term) ||
        !append_raw(remote_cmd, sizeof(remote_cmd), &pos, "; ")) {
        fprintf(stderr, "[agy-arm32] command line too long\n");
        return 1;
    }

    if (cfg.remote_dir[0] != '\0') {
        if (!append_raw(remote_cmd, sizeof(remote_cmd), &pos, "cd ") ||
            !append_sh_quote(remote_cmd, sizeof(remote_cmd), &pos, cfg.remote_dir) ||
            !append_raw(remote_cmd, sizeof(remote_cmd), &pos, " && ")) {
            fprintf(stderr, "[agy-arm32] command line too long\n");
            return 1;
        }
    }

    /* Build agy invocation */
    char agy_cmd[8192];
    size_t apos = 0;
    agy_cmd[0] = '\0';
    if (!append_sh_quote(agy_cmd, sizeof(agy_cmd), &apos, cfg.remote_agy)) {
        return 1;
    }
    for (int i = 1; i < argc; i++) {
        if (!append_raw(agy_cmd, sizeof(agy_cmd), &apos, " ") ||
            !append_sh_quote(agy_cmd, sizeof(agy_cmd), &apos, argv[i])) {
            fprintf(stderr, "[agy-arm32] command line too long\n");
            return 1;
        }
    }

    if (cfg.use_tmux && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) && argc == 1) {
        if (!append_raw(remote_cmd, sizeof(remote_cmd), &pos,
                        "if command -v tmux >/dev/null 2>&1; then "
                        "exec tmux new-session -A -s agy ") ||
            !append_sh_quote(remote_cmd, sizeof(remote_cmd), &pos, agy_cmd) ||
            !append_raw(remote_cmd, sizeof(remote_cmd), &pos, "; else exec ") ||
            !append_raw(remote_cmd, sizeof(remote_cmd), &pos, agy_cmd) ||
            !append_raw(remote_cmd, sizeof(remote_cmd), &pos, "; fi")) {
            fprintf(stderr, "[agy-arm32] command line too long\n");
            return 1;
        }
    } else {
        if (!append_raw(remote_cmd, sizeof(remote_cmd), &pos, "exec ") ||
            !append_raw(remote_cmd, sizeof(remote_cmd), &pos, agy_cmd)) {
            fprintf(stderr, "[agy-arm32] command line too long\n");
            return 1;
        }
    }

    char target[MAX_FIELD * 2];
    format_target(&cfg, target, sizeof(target));

    char ctrl_path[PATH_MAX + 64];
    const char *home = getenv("HOME");
    char ctrl_dir[PATH_MAX];
    snprintf(ctrl_dir, sizeof(ctrl_dir), "%s/.cache/agy-termux", home ? home : "/tmp");
    ensure_dir_recursive(ctrl_dir);
    snprintf(ctrl_path, sizeof(ctrl_path), "ControlPath=%s/ssh-%%r@%%h:%%p", ctrl_dir);

    char ssh_bin[PATH_MAX];
    const char *ssh = resolve_ssh_bin(ssh_bin, sizeof(ssh_bin));

    char *ssh_argv[24];
    int idx = 0;
    ssh_argv[idx++] = (char *)ssh;
    if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
        ssh_argv[idx++] = "-t";
    }
    ssh_argv[idx++] = "-p";
    ssh_argv[idx++] = cfg.port;
    ssh_argv[idx++] = "-o";
    ssh_argv[idx++] = "ServerAliveInterval=20";
    ssh_argv[idx++] = "-o";
    ssh_argv[idx++] = "ServerAliveCountMax=3";
    ssh_argv[idx++] = "-o";
    ssh_argv[idx++] = "ControlMaster=auto";
    ssh_argv[idx++] = "-o";
    ssh_argv[idx++] = "ControlPersist=10m";
    ssh_argv[idx++] = "-o";
    ssh_argv[idx++] = ctrl_path;
    if (cfg.identity[0] != '\0') {
        ssh_argv[idx++] = "-i";
        ssh_argv[idx++] = cfg.identity;
    }
    ssh_argv[idx++] = target;
    ssh_argv[idx++] = remote_cmd;
    ssh_argv[idx] = NULL;

    execvp(ssh, ssh_argv);
    fprintf(stderr, "[agy-arm32] ssh execution failed (%s). Install OpenSSH with: pkg install openssh\n",
            strerror(errno));
    return 127;
}
