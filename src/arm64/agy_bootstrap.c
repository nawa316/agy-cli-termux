/*
 * agy_bootstrap.c — Native Termux ARM64 (Android API 24+) bootstrapper for Antigravity CLI.
 *
 * Targets Android 7.0 – Android 16 aarch64 devices (including Samsung Galaxy Note 9 on Android 10
 * with Linux 4.9 VA39 address space and strict seccomp filters):
 *   - Runs the VA39 + faccessat2-patched linux_arm64 Antigravity CLI via Termux's glibc loader.
 *   - Clears conflicting Android Bionic LD_PRELOAD / LD_LIBRARY_PATH before invoking ld-linux-aarch64.
 *   - Configures Termux TLS CA bundle (SSL_CERT_FILE), Go cgo DNS resolver (GODEBUG=netdns=cgo),
 *     and truecolor terminal hints.
 *   - Automatically detects ARMv8.1-A LSE atomics via getauxval(AT_HWCAP); runs natively on LSE CPUs
 *     (e.g., Note 9 Snapdragon 845 / Exynos 9810) and wraps via qemu-aarch64 on older ARMv8.0-A CPUs.
 *   - Works both inside interactive Termux shells and over SSH sessions into Termux.
 */

#include <asm/hwcap.h>
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/utsname.h>
#include <unistd.h>

#ifndef HWCAP_ATOMICS
#define HWCAP_ATOMICS (1UL << 8)
#endif

#ifndef AGY_TERMUX_VERSION
#define AGY_TERMUX_VERSION "1.5.18"
#endif

#define DEFAULT_TERMUX_PREFIX "/data/data/com.termux/files/usr"

static int has_lse_atomics(void) {
    unsigned long hwcap = getauxval(AT_HWCAP);
    return (hwcap & HWCAP_ATOMICS) != 0;
}

static int env_truthy(const char *name) {
    const char *v = getenv(name);
    return v != NULL && (strcmp(v, "1") == 0 || strcmp(v, "true") == 0);
}

static const char *resolve_prefix(void) {
    const char *prefix = getenv("PREFIX");
    if (prefix != NULL && prefix[0] != '\0') {
        return prefix;
    }
    if (access(DEFAULT_TERMUX_PREFIX "/bin", F_OK) == 0) {
        return DEFAULT_TERMUX_PREFIX;
    }
    return NULL;
}

static int resolve_payload(const char *prefix, char *out, size_t out_len) {
    /* 1. Explicit override */
    const char *override = getenv("AGY_PAYLOAD_PATH");
    if (override != NULL && override[0] != '\0' && access(override, X_OK) == 0) {
        int n = snprintf(out, out_len, "%s", override);
        return n > 0 && (size_t)n < out_len;
    }

    /* 2. Installed Termux .deb location: $PREFIX/lib/agy-cli/agy.va39 */
    int n = snprintf(out, out_len, "%s/lib/agy-cli/agy.va39", prefix);
    if (n > 0 && (size_t)n < out_len && access(out, X_OK) == 0) {
        return 1;
    }

    /* 3. Sibling fallback (relocatable tarball layout): <exe_dir>/agy.va39 */
    char exe_path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len > 0 && (size_t)len < sizeof(exe_path)) {
        exe_path[len] = '\0';
        char *dir = dirname(exe_path);
        n = snprintf(out, out_len, "%s/agy.va39", dir);
        if (n > 0 && (size_t)n < out_len && access(out, X_OK) == 0) {
            return 1;
        }
    }

    return 0;
}

static void print_termux_info(const char *prefix) {
    struct utsname uts;
    char loader[PATH_MAX];
    char cert[PATH_MAX];
    char resolv[PATH_MAX];
    char qemu[PATH_MAX];
    char payload[PATH_MAX];

    snprintf(loader, sizeof(loader), "%s/glibc/lib/ld-linux-aarch64.so.1", prefix);
    snprintf(cert, sizeof(cert), "%s/etc/tls/cert.pem", prefix);
    snprintf(resolv, sizeof(resolv), "%s/etc/resolv.conf", prefix);
    snprintf(qemu, sizeof(qemu), "%s/bin/qemu-aarch64", prefix);

    printf("agy-cli-termux (aarch64) v%s\n", AGY_TERMUX_VERSION);
    if (uname(&uts) == 0) {
        printf("  Kernel         : %s %s (%s)\n", uts.sysname, uts.release, uts.machine);
    }
    printf("  Termux PREFIX  : %s\n", prefix);
    printf("  CPU LSE Atomics: %s\n", has_lse_atomics() ? "yes (native execution)" : "no (requires qemu-aarch64)");
    printf("  glibc loader   : %s (%s)\n", loader, access(loader, X_OK) == 0 ? "OK" : "MISSING");
    printf("  CA bundle      : %s (%s)\n", cert, access(cert, R_OK) == 0 ? "OK" : "MISSING");
    printf("  resolv.conf    : %s (%s)\n", resolv, access(resolv, R_OK) == 0 ? "OK" : "MISSING");
    printf("  qemu-aarch64   : %s (%s)\n", qemu, access(qemu, X_OK) == 0 ? "installed" : "not installed");
    if (resolve_payload(prefix, payload, sizeof(payload))) {
        printf("  VA39 payload   : %s (OK)\n", payload);
    } else {
        printf("  VA39 payload   : MISSING\n");
    }
}

int main(int argc, char **argv) {
    const char *prefix = resolve_prefix();
    if (prefix == NULL) {
        fprintf(stderr,
                "[agy-termux] Error: Termux environment not detected (PREFIX is unset and %s/bin does not exist).\n",
                DEFAULT_TERMUX_PREFIX);
        return 1;
    }

    if (argc == 2 && strcmp(argv[1], "--termux-info") == 0) {
        print_termux_info(prefix);
        return 0;
    }

    char loader[PATH_MAX];
    char lib_path[PATH_MAX];
    char cert_path[PATH_MAX];
    char resolv_path[PATH_MAX];
    char qemu_path[PATH_MAX];
    char payload_path[PATH_MAX];

    int n = snprintf(loader, sizeof(loader), "%s/glibc/lib/ld-linux-aarch64.so.1", prefix);
    if (n <= 0 || (size_t)n >= sizeof(loader) || access(loader, X_OK) != 0) {
        fprintf(stderr, "[agy-termux] Missing Termux glibc loader: %s\n", loader);
        fprintf(stderr, "[agy-termux] Install it with:\n");
        fprintf(stderr, "  pkg install glibc-repo && pkg install glibc\n");
        return 1;
    }

    n = snprintf(cert_path, sizeof(cert_path), "%s/etc/tls/cert.pem", prefix);
    if (n <= 0 || (size_t)n >= sizeof(cert_path) || access(cert_path, R_OK) != 0) {
        fprintf(stderr, "[agy-termux] Missing CA certificate bundle: %s\n", cert_path);
        fprintf(stderr, "[agy-termux] Install it with: pkg install ca-certificates\n");
        return 1;
    }

    n = snprintf(resolv_path, sizeof(resolv_path), "%s/etc/resolv.conf", prefix);
    if (n <= 0 || (size_t)n >= sizeof(resolv_path) || access(resolv_path, R_OK) != 0) {
        fprintf(stderr, "[agy-termux] Missing DNS resolver config: %s\n", resolv_path);
        fprintf(stderr, "[agy-termux] Install it with: pkg install resolv-conf\n");
        return 1;
    }

    if (!resolve_payload(prefix, payload_path, sizeof(payload_path))) {
        fprintf(stderr, "[agy-termux] Missing patched engine binary (agy.va39) under %s/lib/agy-cli/\n", prefix);
        return 1;
    }

    const char *qemu = NULL;
    if (!has_lse_atomics() || env_truthy("AGY_FORCE_QEMU")) {
        n = snprintf(qemu_path, sizeof(qemu_path), "%s/bin/qemu-aarch64", prefix);
        if (n > 0 && (size_t)n < sizeof(qemu_path) && access(qemu_path, X_OK) == 0) {
            qemu = qemu_path;
        } else {
            fprintf(stderr,
                    "[agy-termux] CPU lacks ARMv8.1 LSE atomics (or AGY_FORCE_QEMU=1), and qemu-aarch64 is not installed.\n"
                    "[agy-termux] Install it with: pkg install qemu-user-aarch64\n");
            return 1;
        }
    }

    n = snprintf(lib_path, sizeof(lib_path), "%s/glibc/lib", prefix);
    if (n <= 0 || (size_t)n >= sizeof(lib_path)) {
        return 1;
    }

    /* Strip Bionic preload/library paths that crash glibc's dynamic linker */
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");

    /* Configure Go DNS resolver, TLS CA bundle, and TUI terminal hints */
    setenv("GODEBUG", "netdns=cgo", 1);
    setenv("SSL_CERT_FILE", cert_path, 1);
    if (getenv("COLORTERM") == NULL) {
        setenv("COLORTERM", "truecolor", 0);
    }
    const char *term = getenv("TERM");
    if (term == NULL || term[0] == '\0' || strcmp(term, "dumb") == 0) {
        setenv("TERM", "xterm-256color", 1);
    }

    char **new_argv = calloc((size_t)argc + 6, sizeof(char *));
    if (new_argv == NULL) {
        perror("[agy-termux] calloc");
        return 1;
    }

    int idx = 0;
    const char *exec_target = loader;
    if (qemu != NULL) {
        new_argv[idx++] = (char *)qemu;
        exec_target = qemu;
    }
    new_argv[idx++] = loader;
    new_argv[idx++] = "--library-path";
    new_argv[idx++] = lib_path;
    new_argv[idx++] = payload_path;
    for (int i = 1; i < argc; i++) {
        new_argv[idx++] = argv[i];
    }
    new_argv[idx] = NULL;

    execv(exec_target, new_argv);
    fprintf(stderr, "[agy-termux] execv(%s) failed: %s\n", exec_target, strerror(errno));
    free(new_argv);
    return 127;
}
