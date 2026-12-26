/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_dsuprotocol_h_
#define SDL_dsuprotocol_h_

#include "SDL_internal.h"

/* Cemuhook DSU (DualShock UDP) Protocol Constants */

#define DSU_PROTOCOL_VERSION       1001
#define DSU_SERVER_PORT_DEFAULT    26760
#define DSU_CLIENT_PORT_DEFAULT    0
#define DSU_SERVER_ADDRESS_DEFAULT "127.0.0.1"

/* Magic strings */
#define DSU_MAGIC_CLIENT "DSUC"
#define DSU_MAGIC_SERVER "DSUS"

/* Wire packet sizes (all little-endian on wire, length field excludes 16-byte common header) */
#define DSU_COMMON_HEADER_SIZE      16
#define DSU_HEADER_SIZE             20
#define DSU_PORTS_INFO_REQ_SIZE     28
#define DSU_PORTS_INFO_RESP_MIN     31
#define DSU_DATA_REQ_SIZE           28
#define DSU_DATA_PACKET_SIZE        100
#define DSU_RUMBLE_PACKET_SIZE      23

/* Message types */
typedef enum DSU_MessageType
{
    DSU_MSG_VERSION = 0x100000,
    DSU_MSG_PORTS_INFO = 0x100001,
    DSU_MSG_DATA = 0x100002,
    DSU_MSG_RUMBLE_INFO = 0x110001,
    DSU_MSG_RUMBLE = 0x110002
} DSU_MessageType;

/* Controller slot states */
typedef enum DSU_SlotState
{
    DSU_STATE_DISCONNECTED = 0,
    DSU_STATE_RESERVED = 1,
    DSU_STATE_CONNECTED = 2
} DSU_SlotState;

/* Device models */
typedef enum DSU_DeviceModel
{
    DSU_MODEL_NONE = 0,
    DSU_MODEL_PARTIAL_GYRO = 1,
    DSU_MODEL_FULL_GYRO = 2,
    DSU_MODEL_NO_GYRO = 3
} DSU_DeviceModel;

/* Connection types */
typedef enum DSU_ConnectionType
{
    DSU_CONN_NONE = 0,
    DSU_CONN_USB = 1,
    DSU_CONN_BLUETOOTH = 2
} DSU_ConnectionType;

/* Battery states */
typedef enum DSU_BatteryState
{
    DSU_BATTERY_NONE = 0x00,
    DSU_BATTERY_DYING = 0x01,
    DSU_BATTERY_LOW = 0x02,
    DSU_BATTERY_MEDIUM = 0x03,
    DSU_BATTERY_HIGH = 0x04,
    DSU_BATTERY_FULL = 0x05,
    DSU_BATTERY_CHARGING = 0xEE,
    DSU_BATTERY_CHARGED = 0xEF
} DSU_BatteryState;

/* Button masks for button_states_1 */
#define DSU_BUTTON_SHARE      0x01
#define DSU_BUTTON_L3         0x02
#define DSU_BUTTON_R3         0x04
#define DSU_BUTTON_OPTIONS    0x08
#define DSU_BUTTON_DPAD_UP    0x10
#define DSU_BUTTON_DPAD_RIGHT 0x20
#define DSU_BUTTON_DPAD_DOWN  0x40
#define DSU_BUTTON_DPAD_LEFT  0x80

/* Button masks for button_states_2 */
#define DSU_BUTTON_L2       0x01
#define DSU_BUTTON_R2       0x02
#define DSU_BUTTON_L1       0x04
#define DSU_BUTTON_R1       0x08
#define DSU_BUTTON_TRIANGLE 0x10
#define DSU_BUTTON_CIRCLE   0x20
#define DSU_BUTTON_CROSS    0x40
#define DSU_BUTTON_SQUARE   0x80

/* Maximum number of DSU slots per server */
#define DSU_MAX_SLOTS 4

/* Maximum number of simultaneous DSU servers */
#define DSU_MAX_SERVERS 4

#endif /* SDL_dsuprotocol_h_ */
