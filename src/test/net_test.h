#ifndef FJ_NET_TEST_H
#define FJ_NET_TEST_H

/* -testnet: tests of the network code on the simulated network (net_sim.h), logged to `path`.
   0 if all passed. */
int net_test(const char *path);

/* A loaded level, with the host in it: guests join over a simulated network that loses `loss`
   percent of the packets and delays them `latency` ms (a bit more or less), they play `tics`
   tics, and what they are told is checked against what the host holds. Logs to `path`;
   Halfway, `change` (if given) loads another level and returns 1: the guests are told to load it
   too. 0 if all went well. */
int net_test_level(const char *path, int level, const char *map, int guests, int tics, int loss,
                   int latency, int (*change)(char *map, int size));

#endif
