#ifndef _WIN32
    #define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <signal.h>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include <windows.h>
    #include <direct.h>
    #define getcwd _getcwd
    #define chdir _chdir
    #define rmdir _rmdir
    #define MAKE_DIR(path) _mkdir(path)
    #define PATH_SEPARATOR '\\'
    #ifdef _MSC_VER
        #pragma comment(lib, "ws2_32.lib")
    #endif
#else
    #include <dirent.h>
    #include <unistd.h>
    #include <sys/socket.h>
    #include <netdb.h>
    #include <arpa/inet.h>
    #include <sys/utsname.h>
    #include <pwd.h>
    #define MAKE_DIR(path) mkdir((path), 0755)
    #define PATH_SEPARATOR '/'
#endif

#define MAX_PATH_LEN 4096
#define MAX_INPUT_LEN 2048
#define MAX_HISTORY 1000
#define MAX_ENV_VARS 256

typedef struct {
    char key[256];
    char value[1024];
} EnvVar;

char CURRENT_DIR[MAX_PATH_LEN];
char COMMAND_HISTORY[MAX_HISTORY][MAX_INPUT_LEN];
int history_count = 0;
EnvVar ENVIRONMENT_VARS[MAX_ENV_VARS];
int env_count = 0;
char HOST_NAME[256];
char HOST_IP[64];

const char* COLOR_DEFAULT = "\033[0m";
const char* COLOR_BLACK = "\033[90m";
const char* COLOR_RED = "\033[91m";
const char* COLOR_GREEN = "\033[92m";
const char* COLOR_YELLOW = "\033[93m";
const char* COLOR_BLUE = "\033[94m";
const char* COLOR_MAGENTA = "\033[95m";
const char* COLOR_CYAN = "\033[96m";
const char* COLOR_WHITE = "\033[97m";
const char* COLOR_BRIGHT_RED = "\033[1;31m";
const char* COLOR_BRIGHT_GREEN = "\033[1;32m";
const char* COLOR_BRIGHT_BLUE = "\033[1;34m";
const char* COLOR_BRIGHT_YELLOW = "\033[1;33m";
const char* COLOR_BRIGHT_CYAN = "\033[1;36m";
const char* COLOR_BRIGHT_MAGENTA = "\033[1;35m";

void init_network(void) {
    snprintf(HOST_NAME, sizeof(HOST_NAME), "localhost");
    snprintf(HOST_IP, sizeof(HOST_IP), "127.0.0.1");

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return;
    }
#endif

    if (gethostname(HOST_NAME, sizeof(HOST_NAME) - 1) == 0) {
        HOST_NAME[sizeof(HOST_NAME) - 1] = '\0';
    } else {
        snprintf(HOST_NAME, sizeof(HOST_NAME), "localhost");
    }

    struct hostent* host = gethostbyname(HOST_NAME);
    if (host != NULL &&
        host->h_addr_list != NULL &&
        host->h_addr_list[0] != NULL &&
        host->h_addrtype == AF_INET &&
        host->h_length == (int)sizeof(struct in_addr)) {
        struct in_addr addr;
        memcpy(&addr, host->h_addr_list[0], sizeof(struct in_addr));
        if (inet_ntop(AF_INET, &addr, HOST_IP, sizeof(HOST_IP)) == NULL) {
            snprintf(HOST_IP, sizeof(HOST_IP), "127.0.0.1");
        }
    }
}

void show_banner(void) {
    printf("%s\n", COLOR_BRIGHT_RED);
    printf("████████╗███████╗██████╗░███╗░░░███╗██╗███╗░░██╗░█████╗░██╗░░░░░██╗░░██╗\n");
    printf("╚══██╔══╝██╔════╝██╔══██╗████╗░████║██║████╗░██║██╔══██╗██║░░░░░╚██╗██╔╝\n");
    printf("░░░██║░░░█████╗░░██████╔╝██╔████╔██║██║██╔██╗██║███████║██║░░░░░░╚███╔╝░\n");
    printf("░░░██║░░░██╔══╝░░██╔══██╗██║╚██╔╝██║██║██║╚████║██╔══██║██║░░░░░░██╔██╗░\n");
    printf("░░░██║░░░███████╗██║░░██║██║░╚═╝░██║██║██║░╚███║██║░░██║███████╗██╔╝╚██╗\n");
    printf("░░░╚═╝░░░╚══════╝╚═╝░░╚═╝╚═╝░░░░░╚═╝╚═╝╚═╝░░╚══╝╚═╝░░╚═╝╚══════╝╚═╝░░╚═╝\n");
    printf("%s\n", COLOR_DEFAULT);
    printf("%sTerminalX C edition%s\n", COLOR_BRIGHT_GREEN, COLOR_DEFAULT);
    printf("%sType 'help' for commands.%s\n", COLOR_YELLOW, COLOR_DEFAULT);
}

void cmd_dir(const char* args) {
    const char* path = (args && strlen(args) > 0) ? args : CURRENT_DIR;
    int total_files = 0, total_dirs = 0;
    long long total_size = 0;

#ifdef _WIN32
    char search_path[MAX_PATH_LEN];
    int written = snprintf(search_path, sizeof(search_path), "%s%c*", path, PATH_SEPARATOR);
    if (written < 0 || (size_t)written >= sizeof(search_path)) {
        printf("%sThe specified path is too long.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    WIN32_FIND_DATAA find_data;
    HANDLE hFind = FindFirstFileA(search_path, &find_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        printf("%sThe system cannot find the path specified.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    printf("%s Directory of %s%s\n\n", COLOR_CYAN, path, COLOR_DEFAULT);

    do {
        if (strcmp(find_data.cFileName, ".") == 0 || strcmp(find_data.cFileName, "..") == 0) {
            continue;
        }

        FILETIME local_ft;
        SYSTEMTIME st;
        char timebuf[64];
        if (FileTimeToLocalFileTime(&find_data.ftLastWriteTime, &local_ft) &&
            FileTimeToSystemTime(&local_ft, &st)) {
            int hour12 = st.wHour % 12;
            if (hour12 == 0) hour12 = 12;
            snprintf(timebuf, sizeof(timebuf), "%02u/%02u/%04u  %02d:%02u %s",
                     st.wMonth, st.wDay, st.wYear, hour12, st.wMinute,
                     (st.wHour >= 12) ? "PM" : "AM");
        } else {
            snprintf(timebuf, sizeof(timebuf), "00/00/0000  00:00 AM");
        }

        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            printf("%s    %s<DIR>%s          %s\n", timebuf, COLOR_BLUE, COLOR_DEFAULT, find_data.cFileName);
            total_dirs++;
        } else {
            LARGE_INTEGER fsize;
            fsize.LowPart = find_data.nFileSizeLow;
            fsize.HighPart = (LONG)find_data.nFileSizeHigh;
            printf("%s        %12lld %s\n", timebuf, (long long)fsize.QuadPart, find_data.cFileName);
            total_files++;
            total_size += (long long)fsize.QuadPart;
        }
    } while (FindNextFileA(hFind, &find_data) != 0);

    FindClose(hFind);
#else
    DIR* dir = opendir(path);

    if (!dir) {
        printf("%sThe system cannot find the path specified.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    printf("%s Directory of %s%s\n\n", COLOR_CYAN, path, COLOR_DEFAULT);

    struct dirent* entry;

    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        char fullpath[MAX_PATH_LEN];
        int written = snprintf(fullpath, sizeof(fullpath), "%s%c%s", path, PATH_SEPARATOR, entry->d_name);
        if (written < 0 || (size_t)written >= sizeof(fullpath)) {
            continue;
        }

        struct stat st;
        if (stat(fullpath, &st) == 0) {
            char timebuf[64];
            struct tm* tm_info = localtime(&st.st_mtime);
            if (tm_info != NULL) {
                strftime(timebuf, sizeof(timebuf), "%m/%d/%Y  %I:%M %p", tm_info);
            } else {
                snprintf(timebuf, sizeof(timebuf), "00/00/0000  00:00 AM");
            }

            if (S_ISDIR(st.st_mode)) {
                printf("%s    %s<DIR>%s          %s\n", timebuf, COLOR_BLUE, COLOR_DEFAULT, entry->d_name);
                total_dirs++;
            } else {
                printf("%s        %12lld %s\n", timebuf, (long long)st.st_size, entry->d_name);
                total_files++;
                total_size += (long long)st.st_size;
            }
        }
    }

    closedir(dir);
#endif

    printf("%s%15d File(s) %15lld bytes%s\n", COLOR_GREEN, total_files, total_size, COLOR_DEFAULT);
    printf("%s%15d Dir(s)%s\n", COLOR_GREEN, total_dirs, COLOR_DEFAULT);
}

void cmd_cd(const char* args) {
    if (!args || strlen(args) == 0) {
        printf("%s\n", CURRENT_DIR);
        return;
    }

    if (chdir(args) == 0) {
        if (getcwd(CURRENT_DIR, sizeof(CURRENT_DIR)) == NULL) {
            printf("%sWarning: unable to determine current directory.%s\n", COLOR_YELLOW, COLOR_DEFAULT);
        }
    } else {
        printf("%sThe system cannot find the path specified.%s\n", COLOR_RED, COLOR_DEFAULT);
    }
}

void cmd_md(const char* args) {
    if (!args || strlen(args) == 0) {
        printf("%sThe syntax of the command is incorrect.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    if (MAKE_DIR(args) == 0) {
        printf("%sDirectory created successfully.%s\n", COLOR_GREEN, COLOR_DEFAULT);
    } else {
        printf("%sError creating directory.%s\n", COLOR_RED, COLOR_DEFAULT);
    }
}

void cmd_type(const char* args) {
    if (!args || strlen(args) == 0) {
        printf("%sThe syntax of the command is incorrect.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    FILE* fp = fopen(args, "r");
    if (!fp) {
        printf("%sThe system cannot find the file specified.%s\n", COLOR_RED, COLOR_DEFAULT);
        return;
    }

    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), fp)) {
        printf("%s", buffer);
    }

    fclose(fp);
}

void cmd_ver(void) {
    printf("%sTerminalX C edition%s\n", COLOR_GREEN, COLOR_DEFAULT);
#ifdef _WIN32
    printf("%sBased on: Windows%s\n", COLOR_CYAN, COLOR_DEFAULT);
#else
    struct utsname uts;
    if (uname(&uts) == 0) {
        printf("%sBased on: %s %s%s\n", COLOR_CYAN, uts.sysname, uts.release, COLOR_DEFAULT);
    }
#endif
}

void cmd_hostname(void) {
    printf("%s\n", HOST_NAME);
}

void cmd_ipconfig(void) {
    printf("Host name: %s\n", HOST_NAME);
    printf("IPv4 address: %s\n", HOST_IP);
}

void cmd_echo(const char* args) {
    if (!args || strlen(args) == 0) {
        printf("ECHO is ON.\n");
    } else {
        printf("%s\n", args);
    }
}

void cmd_clear(void) {
    printf("\033[2J\033[H");
    fflush(stdout);
}

void cmd_help(const char* args) {
    (void)args;
    printf("%s=== TerminalX Help ===%s\n\n", COLOR_BRIGHT_CYAN, COLOR_DEFAULT);
    printf("%sFile & Directory Commands:%s\n", COLOR_YELLOW, COLOR_DEFAULT);
    printf("  DIR [path]                       - List directory contents\n");
    printf("  CD [path]                        - Change directory\n");
    printf("  PWD                              - Print working directory\n");
    printf("  MD path                          - Create directory\n");
    printf("  TYPE filename                    - Display file contents\n\n");
    printf("%sSystem Information:%s\n", COLOR_YELLOW, COLOR_DEFAULT);
    printf("  VER                              - Display version information\n");
    printf("  HOSTNAME                         - Display computer name\n");
    printf("  IPCONFIG                         - Display network configuration\n\n");
    printf("%sUtility Commands:%s\n", COLOR_YELLOW, COLOR_DEFAULT);
    printf("  ECHO [message]                   - Display message\n");
    printf("  CLS                              - Clear screen\n");
    printf("  HELP                             - Display help information\n");
    printf("  EXIT                             - Exit TerminalX\n\n");
}

int cmd_quit(void) {
    printf("%sThank you for using TerminalX!%s\n", COLOR_GREEN, COLOR_DEFAULT);
    return 1;
}

int process_command(char* input) {
    char* cmd = strtok(input, " \t");
    if (!cmd) return 0;

    char* args = strtok(NULL, "");
    if (args) {
        while (*args && isspace((unsigned char)*args)) {
            args++;
        }
        if (*args == '\0') {
            args = NULL;
        }
    }

    for (int i = 0; cmd[i]; i++) {
        cmd[i] = (char)tolower((unsigned char)cmd[i]);
    }

    if (strcmp(cmd, "dir") == 0 || strcmp(cmd, "ls") == 0) {
        cmd_dir(args);
    } else if (strcmp(cmd, "cd") == 0) {
        cmd_cd(args);
    } else if (strcmp(cmd, "pwd") == 0) {
        cmd_cd(NULL);
    } else if (strcmp(cmd, "md") == 0 || strcmp(cmd, "mkdir") == 0) {
        cmd_md(args);
    } else if (strcmp(cmd, "type") == 0 || strcmp(cmd, "cat") == 0) {
        cmd_type(args);
    } else if (strcmp(cmd, "ver") == 0 || strcmp(cmd, "version") == 0) {
        cmd_ver();
    } else if (strcmp(cmd, "hostname") == 0) {
        cmd_hostname();
    } else if (strcmp(cmd, "ipconfig") == 0) {
        cmd_ipconfig();
    } else if (strcmp(cmd, "echo") == 0) {
        cmd_echo(args);
    } else if (strcmp(cmd, "cls") == 0 || strcmp(cmd, "clear") == 0) {
        cmd_clear();
    } else if (strcmp(cmd, "help") == 0) {
        cmd_help(args);
    } else if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
        return 1;
    } else {
        printf("%s'%s' is not recognized as an internal or external command,\n", COLOR_RED, cmd);
        printf("operable program or batch file.%s\n", COLOR_DEFAULT);
    }

    return 0;
}

int main(void) {
    init_network();
    if (getcwd(CURRENT_DIR, sizeof(CURRENT_DIR)) == NULL) {
        snprintf(CURRENT_DIR, sizeof(CURRENT_DIR), ".");
    }

    cmd_clear();
    show_banner();

    char input[MAX_INPUT_LEN];

    while (1) {
        printf("%s%s>%s ", COLOR_CYAN, CURRENT_DIR, COLOR_DEFAULT);
        fflush(stdout);

        if (!fgets(input, sizeof(input), stdin)) {
            break;
        }

        if (strchr(input, '\n') == NULL) {
            int ch;
            while ((ch = getchar()) != '\n' && ch != EOF) {
                /* drain overly long input line */
            }
        }

        input[strcspn(input, "\r\n")] = '\0';

        char* trimmed = input;
        while (*trimmed && isspace((unsigned char)*trimmed)) {
            trimmed++;
        }

        if (*trimmed == '\0') {
            continue;
        }

        if (history_count < MAX_HISTORY) {
            strncpy(COMMAND_HISTORY[history_count], trimmed, MAX_INPUT_LEN - 1);
            COMMAND_HISTORY[history_count][MAX_INPUT_LEN - 1] = '\0';
            history_count++;
        }

        if (process_command(trimmed)) {
            break;
        }
    }

    cmd_quit();

#ifdef _WIN32
    WSACleanup();
#endif

    return 0;
}
