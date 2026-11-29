/**
 * @file    n2k_node.h
 * @brief   Phase 4: the board as an NMEA 2000 node (ttlappalainen/NMEA2000).
 *
 * One task runs the library: address claim, ISO requests, product
 * information, heartbeat, and a test PGN (127250 Vessel Heading, once a
 * second). In FDCAN loopback mode it also runs a self-test that plays a
 * second node (source address 50) and checks the library's answers.
 */
#ifndef N2K_NODE_H
#define N2K_NODE_H

#ifdef __cplusplus
extern "C" {
#endif

/** Create the NMEA 2000 task. Call after can_bus_start(). */
void n2k_node_start(void);

#ifdef __cplusplus
}
#endif

#endif /* N2K_NODE_H */
