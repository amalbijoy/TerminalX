/* TerminalX native edition. Build this translation unit with its native/ directory. */
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#define __USE_MINGW_ANSI_STDIO 1
#else
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#endif

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <direct.h>
#include <io.h>
#include <sys/utime.h>
#define utime _utime
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define isatty _isatty
#define fileno _fileno
#ifndef S_IWUSR
#define S_IWUSR _S_IWRITE
#endif
#else
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <pwd.h>
#include <spawn.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>
#ifdef __APPLE__
#include <crt_externs.h>
#include <libproc.h>
#include <mach/mach.h>
#endif
#endif

#include "native/registry.inc"
#include "native/core.h"
#include "native/files.h"
#include "native/text.h"
#include "native/session.h"
#include "native/network.h"
#include "native/system.h"

static void show_banner(void) {
    printf("%s\n", colored ? "\033[1;31m" : "");
    printf("████████╗███████╗██████╗░███╗░░░███╗██╗███╗░░██╗░█████╗░██╗░░░░░██╗░░██╗\n");
    printf("╚══██╔══╝██╔════╝██╔══██╗████╗░████║██║████╗░██║██╔══██╗██║░░░░░╚██╗██╔╝\n");
    printf("░░░██║░░░█████╗░░██████╔╝██╔████╔██║██║██╔██╗██║███████║██║░░░░░░╚███╔╝░\n");
    printf("░░░██║░░░██╔══╝░░██╔══██╗██║╚██╔╝██║██║██║╚████║██╔══██║██║░░░░░░██╔██╗░\n");
    printf("░░░██║░░░███████╗██║░░██║██║░╚═╝░██║██║██║░╚███║██║░░██║███████╗██╔╝╚██╗\n");
    printf("░░░╚═╝░░░╚══════╝╚═╝░░╚═╝╚═╝░░░░░╚═╝╚═╝╚═╝░░╚══╝╚═╝░░╚═╝╚══════╝╚═╝░░╚═╝\n");
    printf("%s\n", reset_color());
    printf("%sTerminalX [Version " TX_VERSION "]%s\n", colored ? "\033[1;32m" : "", reset_color());
    puts("Type HELP for commands.");
}

static bool execute_line(char *line) {
    size_t n = strcspn(line, " \t\v\f\r\n");
    if (!n) return false;
    current = lookup(slice(line, n));
    if (!current) {
        external(line);
        return false;
    }
    char *args = trim(line + n);
    if (*args && !strchr(current->usage, ' ')) {
        error_msg(join("Usage: ", current->usage));
        return false;
    }
    /* No default: compiling with -Wswitch catches new, unhandled commands. */
    switch (current->id) {
        case TX_DIR: list_dir(args, false); break;
        case TX_ATTRIB: list_dir(args, true); break;
        case TX_TREE: tree(args); break;
        case TX_CD: change_dir(args); break;
        case TX_MD: make_dirs(args); break;
        case TX_RD: remove_paths(args, true); break;
        case TX_DEL: remove_paths(args, false); break;
        case TX_REN: case TX_MOVE: case TX_COPY: transfer(current->id, args); break;
        case TX_TOUCH: touch_file(args); break;
        case TX_TYPE: case TX_MORE: case TX_HEAD: case TX_TAIL:
        case TX_FINDSTR: case TX_SORT: text_file(current->id, args); break;
        case TX_FC: compare_text(args); break;
        case TX_VER: system_info(false); break;
        case TX_SYSTEMINFO: system_info(true); break;
        case TX_HOSTNAME: puts(host_name()); break;
        case TX_WHOAMI: whoami(); break;
        case TX_DATE: date_time(true); break;
        case TX_TIME: date_time(false); break;
        case TX_TASKLIST: list_processes(&(ProcessQuery){0}); break;
        case TX_TASKKILL: taskkill(args); break;
        case TX_IPCONFIG: ipconfig(args); break;
        case TX_NSLOOKUP: resolve_host(args); break;
        case TX_NETSTAT: netstat_options(args); break;
        case TX_PING: ping_host(args); break;
        case TX_DISKPART: disk_usage(); break;
        case TX_SET: set_variable(args); break;
        case TX_PATH:
            if (*args) update_variable("PATH", args);
            else printf("PATH=%s\n", getenv("PATH") ? getenv("PATH") : "");
            break;
        case TX_ECHO: echo_text(args); break;
        case TX_COMPACT: puts("COMPACT is unsupported. No files were compressed."); break;
        case TX_CIPHER: puts("CIPHER is unsupported. No files were encrypted or data overwritten."); break;
        case TX_WHERE: where_program(args); break;
        case TX_TIMEOUT: wait_seconds(args); break;
        case TX_TITLE: title(args); break;
        case TX_COLOR: set_color(args); break;
        case TX_HELP: help(args); break;
        case TX_CLEAR: clear_screen(); break;
        case TX_QUIT: return true;
    }
    return false;
}

static char *prompt_dir(char *path) {
    const char *home = home_dir();
#ifdef _WIN32
    if (home && *home && isatty(fileno(stdin)) && !strchr(path, ':')) {
#else
    if (home && *home && isatty(fileno(stdin))) {
#endif
        size_t n = strlen(home);
        if (!strncmp(path, home, n) && (!path[n] || separator(path[n])))
            return join("~", path + n);
    }
    return path;
}

int main(void) {
    interactive = isatty(fileno(stdout)) != 0;
    colored = interactive && !getenv("NO_COLOR");
#ifdef _WIN32
    WSADATA wsa;
    bool sockets = WSAStartup(MAKEWORD(2,2), &wsa) == 0;
    signal(SIGINT, on_interrupt);
    setlocale(LC_CTYPE, ".UTF8");
    if (interactive) {
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode;
        if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
#else
    struct sigaction action = {0};
    action.sa_handler = on_interrupt;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
#endif
    clear_screen();
    show_banner();
    for (;;) {
        release_command();
        if (interrupted) {
            interrupted = 0;
            clearerr(stdin);
            puts("^C");
#ifdef _WIN32
            signal(SIGINT, on_interrupt);
#endif
        }
        char *dir = cwd();
        if (!dir) {
            const char *home = home_dir();
            if (!home || chdir(home) || !(dir = cwd())) { perror("TerminalX"); break; }
        }
        printf("%s%s>%s", colored ? prompt_color : "", prompt_dir(dir), reset_color());
        Buffer input = {0};
        char *line = ask("", &input);
        if (interrupted) continue;
        if (!line) { putchar('\n'); break; }
        if (execute_line(line)) break;
    }
    release_command();
    puts("Thank you for using TerminalX!");
#ifdef _WIN32
    if (sockets) WSACleanup();
#endif
    return 0;
}
