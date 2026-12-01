/* The network of the live system: NetworkManager, through nmcli. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_NET_H
#define WMOS_NET_H

#include <stddef.h>

enum { NET_DEVICES = 16, NET_NETWORKS = 64 };

typedef struct {
	char name[32], type[24], state[64], connection[128];
} NetDevice;

typedef struct {
	char ssid[128], security[48];
	int signal, in_use, saved;
	char uuid[40];	/* of the saved connection */
} NetNetwork;

typedef struct {
	int running;	/* NetworkManager answers */
	int radio;	/* Wi-Fi is on */
	int online;	/* -1 not known yet, 0 the packages cannot be reached, 1 they can */
	NetDevice devices[NET_DEVICES];
	int device_count;
	NetNetwork networks[NET_NETWORKS];
	int network_count;
	char address[64], gateway[64], dns[128];	/* of the device that is connected */
} NetState;

/* what can be asked; the answer is the program's message, "" when all went well */
typedef void NetDone(const char *problem, void *data);
typedef void NetChanged(void *data);

/* Reads the network now and every few seconds; changed is called after each reading. */
void net_start(NetChanged *changed, void *data);
void net_stop(void);
const NetState *net_state(void);
int net_busy(void);
const NetDevice *net_device(const char *type);
int net_connected(const NetDevice *d);

void net_radio(int on, NetDone *done, void *data);
void net_rescan(NetDone *done, void *data);
/* password: NULL or "" for an open network or a saved one */
void net_join(const char *ssid, const char *security, const char *password, int hidden, NetDone *done, void *data);
void net_connect_device(const char *device, NetDone *done, void *data);
void net_disconnect_device(const char *device, NetDone *done, void *data);
void net_forget(const char *uuid, NetDone *done, void *data);

/* pure functions, tested alone */
int net_split(char *line, char **fields, int max);
void net_keyfile_escape(char *out, size_t size, const char *value, int list);

#endif
