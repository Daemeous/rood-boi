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
/* T1 W3: the game served a request it took (after its handler returned): the connection's next request may be answered on the
 * RPC thread again. */
void pc_rpc_transport_done(pc_rpc_peer peer);
/* Asked on the RPC thread for each request line, when its connection has no request the game has not served (each connection's
 * replies stay in the order it asked): 1 when it answered the line there (pc_rpc_transport_reply), 0 to queue it to the game.
 * NULL: every line goes to the game. Setting it waits for a line being answered with the one before (an engine reload). */
typedef int (*pc_rpc_host_answer)(pc_rpc_peer peer, const char* line);
void pc_rpc_transport_host(pc_rpc_host_answer answer);
/* The caller is the RPC thread. */
int pc_rpc_transport_on_thread(void);

#endif
