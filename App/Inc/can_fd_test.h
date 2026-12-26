/**
 * @file    can_fd_test.h
 * @brief   CAN FD test (CAN_FD_TEST build): 64-byte FD frames with bit rate
 *          switching, sent once a second, plus an echo of frames from the PC.
 */
#ifndef CAN_FD_TEST_H
#define CAN_FD_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

/** Create the test task. Call after can_bus_start(). */
void can_fd_test_start(void);

#ifdef __cplusplus
}
#endif

#endif /* CAN_FD_TEST_H */
