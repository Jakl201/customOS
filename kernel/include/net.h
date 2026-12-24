#pragma once
#include <vfs.h>

#define XEV_VERSION "Xevyron OS 0.10.0"

/* Network interface drivers register one of these. */
struct netdev {
    char name[16], driver[16];
    u8 mac[6];
    bool full;                               /* full duplex */
    bool wireless;
    u32 speed;                               /* Mbit/s, while there is a link */
    bool (*tx)(struct netdev *d, const void *frame, size_t len);
    void (*poll)(struct netdev *d);          /* deliver received frames via net_rx_frame() */
    bool (*link)(struct netdev *d);
    void *priv;
    void (*sink)(struct netdev *d, const void *frame, size_t len); /* set: what arrives goes there, and programs do not use this one */
    struct netdev *next;
    u64 rx_packets, tx_packets, rx_bytes, tx_bytes, rx_dropped;
};
void net_init(void);
void net_register(struct netdev *d);
struct netdev *net_find(const char *name);
void net_wake(void);                         /* from the driver's interrupt handler */
void net_rx_frame(struct netdev *d, const void *frame, size_t len);
int  net_info(struct netinfo *o);

/* sockets */
int     sock_create(int type, struct file **out);
int     sock_bind(struct file *f, const struct sockaddr *a);
int     sock_connect(struct file *f, const struct sockaddr *a);
int     sock_listen(struct file *f, int backlog);
int     sock_accept(struct file *f, struct file **out, struct sockaddr *peer);
int     sock_shutdown(struct file *f);
ssize_t sock_sendto(struct file *f, const void *b, size_t n, const struct sockaddr *a);
ssize_t sock_recvfrom(struct file *f, void *b, size_t n, struct sockaddr *a, u64 timeout_ns);
