/**
 * @file    can_loopback.h
 * @brief   Phase 1 test: FDCAN1 sends frames to itself and checks them.
 */
#ifndef CAN_LOOPBACK_H
#define CAN_LOOPBACK_H

#ifdef __cplusplus
extern "C" {
#endif

/** Create the test task. Call after can_bus_start(). */
void can_loopback_start(void);

#ifdef __cplusplus
}
#endif

#endif /* CAN_LOOPBACK_H */
