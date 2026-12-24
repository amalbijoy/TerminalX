/* No DNS or adapter lookup is required to start the command loop. */
static const char *host_name(void) {
    char *name = alloc_items(1024, 1);
    return gethostname(name, 1023) == 0 ? name : "localhost";
}

static const char *address_string(const struct sockaddr *address) {
    if (!address) return NULL;
    const void *bytes;
    if (address->sa_family == AF_INET)
        bytes = &((const struct sockaddr_in *)address)->sin_addr;
    else if (address->sa_family == AF_INET6)
        bytes = &((const struct sockaddr_in6 *)address)->sin6_addr;
    else return NULL;
    return inet_ntop(address->sa_family, bytes, alloc_items(INET6_ADDRSTRLEN, 1), INET6_ADDRSTRLEN);
}

static void print_address(const char *name, const char *address, const char *mask) {
    if (!address) return;
    printf("%s: %s", name, address);
    if (mask) printf("  mask %s", mask);
    putchar('\n');
}

static void ipconfig(char *args) {
    if (*args && !equal(args, "/all")) { usage(); return; }
    printf("Host name: %s\n", host_name());
#ifdef _WIN32
    ULONG size = 15000;
    IP_ADAPTER_ADDRESSES *list = NULL;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; tries++) {
        list = alloc_items(size, 1);
        rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, NULL, list, &size);
    }
    if (rc != NO_ERROR) { error_msg("Interface information unavailable."); return; }
    for (IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
        int n = WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, NULL, 0, NULL, NULL);
        char *name = alloc_items((size_t)(n > 0 ? n : 0) + 1, 1);
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, n, NULL, NULL);
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
            const struct sockaddr *addr = u->Address.lpSockaddr;
            if (!addr) continue;
            int bytes = addr->sa_family == AF_INET ? 4 : 16;
            int bits = u->OnLinkPrefixLength;
            unsigned char mask[16] = {0};
            char text[INET6_ADDRSTRLEN];
            const char *m = NULL;
            if (*args && bits <= bytes * 8) {
                for (int k = 0; k < bits; ++k)
                    mask[k / 8] = (unsigned char)(mask[k / 8] | (128 >> (k % 8)));
                m = inet_ntop(addr->sa_family, mask, text, sizeof(text));
            }
            print_address(n > 0 ? name : a->AdapterName, address_string(addr), m);
        }
    }
#else
    struct ifaddrs *interfaces;
    if (getifaddrs(&interfaces)) { error_msg(strerror(errno)); return; }
    for (struct ifaddrs *it = interfaces; it; it = it->ifa_next)
        print_address(it->ifa_name, address_string(it->ifa_addr),
                      *args ? address_string(it->ifa_netmask) : NULL);
    freeifaddrs(interfaces);
#endif
}

static void resolve_host(char *host) {
    Buffer answer = {0};
    if (!*host) host = ask("Host name: ", &answer);
    if (!host || !*host) return;
    struct addrinfo hints = {0}, *results = NULL;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, NULL, &hints, &results);
    if (rc) { error_msg(gai_strerror(rc)); return; }
    Strings addresses = {0};
    for (struct addrinfo *it = results; it; it = it->ai_next) {
        const char *s = address_string(it->ai_addr);
        if (s) push(&addresses, duplicate(s));
    }
    freeaddrinfo(results);
    sort_strings(&addresses);
    for (size_t i = 0; i < addresses.n; i++)
        if (!i || strcmp(addresses.v[i-1], addresses.v[i])) printf("%s: %s\n", host, addresses.v[i]);
}

static void ping_host(char *args) {
    Strings words = {0};
    if (!split_fields(args, &words, false)) return;
    char *host = NULL;
    bool continuous = false;
    unsigned long count = 0;
    for (size_t i = 0; i < words.n; i++) {
        char *s = words.v[i];
        if (equal(s, "-t") && !count && !continuous) continuous = true;
        else if ((equal(s, "-c") || equal(s, "-n")) && !count && !continuous) {
            if (++i >= words.n || !decimal(words.v[i], &count) || !count) {
                printf("PING: Expected a positive count after %s.\n", s);
                return;
            }
        } else if (!host && (isalnum((unsigned char)*s) || *s == ':')) {
            for (char *p = s; *p; p++) {
                if (!isalnum((unsigned char)*p) && !strchr(".:-", *p)) { usage(); return; }
            }
            host = s;
        } else { usage(); return; }
    }
    if (!host) { usage(); return; }
    char times[24];
    snprintf(times, sizeof(times), "%lu", count ? count : 4);
    char cmd[] = "ping";
#ifdef _WIN32
    char flag_n[] = "-n", flag_t[] = "-t";
    char *normal[] = {cmd, flag_n, times, host, NULL};
    char *forever[] = {cmd, flag_t, host, NULL};
#else
    char flag_c[] = "-c";
    char *normal[] = {cmd, flag_c, times, host, NULL};
    char *forever[] = {cmd, host, NULL};
#endif
    run_program(continuous ? forever : normal);
}

static void netstat_options(char *args) {
    Strings opts = {0};
    push(&opts, duplicate("netstat"));
    if (!split_fields(args, &opts, false)) return;
#ifdef __linux__
    if (opts.n == 1) push(&opts, duplicate("-tuln"));
#endif
    run_program(opts.v);
}
