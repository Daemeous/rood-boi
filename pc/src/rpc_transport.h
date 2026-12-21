/* The developer RPC's transport (rpc_transport.c; T1 W2): the socket work on a thread of its own. */
#ifndef ROOD_RPC_TRANSPORT_H
#define ROOD_RPC_TRANSPORT_H
#include <stddef.h>

/* A connection: its slot and a serial, so a reply meant for a closed connection never reaches the one that took its slot. Never 0. */
typedef unsigned pc_rpc_peer;
enum { PC_RPC_PEERS = 4 };
static inline int pc_rpc_peer_slot(pc_rpc_peer peer) { return (int)(peer % PC_RPC_PEERS); }

/* Opens the listener ROOD_RPC names (once per process: later calls, an engine reload's included, return at once) and starts the RPC
 * thread. 1 when it listens. */
int pc_rpc_transport_start(void);
/* The next request line, in the order the lines arrived (malloc'd: the caller frees it); 0 when none is waiting. */
int pc_rpc_transport_take(pc_rpc_peer* peer, char** line);
/* A reply's bytes, written by the RPC thread as the connection takes them (dropped when it has closed). */
void pc_rpc_transport_reply(pc_rpc_peer peer, const char* text, size_t length);
/* The connection is open. */
int pc_rpc_transport_open(pc_rpc_peer peer);
/* Until a request is waiting or ms pass; 1 when one is. */
int pc_rpc_transport_wait(int ms);
/* Until every queued reply is written or ms pass: before the process exits or runs another program. */
void pc_rpc_transport_flush(int ms);

#endif
