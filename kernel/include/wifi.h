#pragma once
#include <net.h>
#include <sched.h>

/* The part of a wireless network that is the same for every adapter is in wifi.c. A driver moves frames and tells its chip
 * which channel, which station and which keys to use. */
struct wifi_bss {               /* an access point */
    u8 bssid[6], channel;
    bool five, privacy;         /* five: in the 5 GHz band */
    u8 security;                /* WIFI_OPEN ... */
    u8 ssid_len, rsn_len, nrates, dtim_period, dtim_count;
    char ssid[33];
    u8 rsn[64];                 /* as it is in the beacon, to be compared with what comes with the keys */
    u8 rates[16];               /* in 500 kbit/s; the upper bit: everybody has to know this one */
    u16 interval, caps;
    i32 signal;
    u64 tsf, seen;              /* its clock, and ours at that moment */
    u32 stamp;                  /* and that of the adapter */
};
struct wifi_key { bool group; u8 id, key[16]; u64 pn; }; /* pn: the number of the last frame that was sent with it */
struct wifi_rxinfo { i32 signal; u8 channel; bool decrypted; u32 stamp; };
struct wifi;
#define WTX_PLAIN 1             /* not to be encrypted, although there is a key */
#define WTX_SURE  2             /* important: at the lowest rate */
struct wifi_ops {               /* only poll and tx may be called by other threads than that of the driver. Results: 0 or an error */
    int  (*scan)(struct wifi *w, const char *ssid); /* all channels, comes back when it is done. ssid: also ask for this one by name */
    int  (*prepare)(struct wifi *w, const struct wifi_bss *b); /* be on its channel and stay there for a while */
    void (*stay)(struct wifi *w);                   /* and do not leave it yet: the next answer is important */
    int  (*joined)(struct wifi *w, const struct wifi_bss *b, u32 aid);
    void (*leave)(struct wifi *w);
    int  (*key)(struct wifi *w, const struct wifi_key *k);
    bool (*tx)(struct wifi *w, const u8 *head, u32 hlen, const void *body, size_t len, u32 flags); /* head: 24 bytes of 802.11 and maybe more */
    void (*poll)(struct wifi *w);                   /* hand over what has arrived with wifi_rx() */
};
struct wframe { struct wframe *next; u32 kind, len; bool decrypted; u8 d[]; };
struct wqueue { struct wframe *head, **tail; u32 n; };
#define MAX_BSS 64
struct wifi {
    struct netdev nd;           /* the driver sets name, driver, mac */
    const struct wifi_ops *ops;
    void *priv;
    struct waitq q;             /* the driver's thread sleeps here */
    volatile bool event;
    bool on, failed;            /* on: the user wants it. failed: set by the driver when the adapter has to be started again */
    u32 state, why, changes, joins, joins_done;
    bool scan_wanted, scanning, known;
    u64 scanned;
    struct wifijoin want;       /* with an empty name: leave */
    struct wifi_bss list[MAX_BSS], cur;
    u32 nlist;
    bool prepared, associated, open; /* open: programs may use it */
    u16 seq, last_seq[17];
    u64 heard, probed;          /* when the access point has been heard for the last time */
    struct wqueue mgmt, data;
    /* the keys */
    u8 ptk[48], next_ptk[48], anonce[32], snonce[32], gtk[4][16];
    bool have_ptk, have_next, have_gtk[4], have_replay;
    u64 replay, pn[17], group_pn[4];
    u32 asked;                  /* how often the access point has sent the first message */
    u32 replays, undecrypted;
};
void wifi_register(struct wifi *w);     /* once, when the address is known */
void wifi_wake(struct wifi *w);         /* also from interrupts */
void wifi_wait(struct wifi *w, u64 deadline); /* for the driver's thread: sleeps until something happens and takes it in */
void wifi_run(struct wifi *w);          /* the adapter works: comes back when it is to be stopped or started again */
void wifi_down(struct wifi *w, u32 why);/* the adapter has been stopped */
void wifi_rx(struct wifi *w, const u8 *f, size_t n, const struct wifi_rxinfo *i);
i64  wifi_call(int op, u64 arg, u64 max);
