#pragma once
#include <netinet/in.h>
in_addr_t inet_addr(const char *s);
int inet_aton(const char *s, struct in_addr *a), inet_pton(int family, const char *s, void *to);
char *inet_ntoa(struct in_addr a);
const char *inet_ntop(int family, const void *a, char *s, socklen_t n);
