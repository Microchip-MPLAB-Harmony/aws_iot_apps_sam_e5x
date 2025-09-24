/*******************************************************************************
  Network Interface configuration file

  Summary:
    Network Configuration file for FreeRTOS-Plus-TCP stack
    
  Description:
    - PIC32 configuration definitions for the FreeRTOS TCP/IP stack
*******************************************************************************/
/*
Copyright (C) 2025, Microchip Technology Inc., and its subsidiaries. All rights reserved.

The software and documentation is provided by microchip and its contributors
"as is" and any express, implied or statutory warranties, including, but not
limited to, the implied warranties of merchantability, fitness for a particular
purpose and non-infringement of third party intellectual property rights are
disclaimed to the fullest extent permitted by law. In no event shall microchip
or its contributors be liable for any direct, indirect, incidental, special,
exemplary, or consequential damages (including, but not limited to, procurement
of substitute goods or services; loss of use, data, or profits; or business
interruption) however caused and on any theory of liability, whether in contract,
strict liability, or tort (including negligence or otherwise) arising in any way
out of the use of the software and documentation, even if advised of the
possibility of such damage.

Except as expressly permitted hereunder and subject to the applicable license terms
for any third-party software incorporated in the software and any applicable open
source software license terms, no license or other rights, whether express or
implied, are granted under any patent or other intellectual property rights of
Microchip or any third party.
*/

#ifndef _PIC32_NETWORKCONFIG_H_
#define _PIC32_NETWORKCONFIG_H_

// FreeRTOS environment configuration

#define PIC32_MAC_TASK_NAME           "MacTask"
#define PIC32_MAC_TASK_STACK_SIZE     ( 2 * configMINIMAL_STACK_SIZE )

#define PIC32_MAC_TASK_PRI            (configMAX_PRIORITIES - 1)

// initialization done timeout 
#define PIC32_MAC_INIT_TIMEOUT        (pdMS_TO_TICKS(1000))


// delay to sleep while waiting for initialization to complete
#define PIC32_MAC_TASK_INIT_PENDING_DELAY  (pdMS_TO_TICKS(10))

#define PIC32_MAC_TIMER_NAME           "MacTmr"
#define PIC32_MAC_TIMER_PERIOD         (pdMS_TO_TICKS(50))


// standard PIC32 MAC driver configuration
// taken from system_config.h !

// basic debug mode
#define PIC32_MAC_DEBUG             0

// debug console commands
#define PIC32_MAC_DEBUG_COMMANDS    1

// debug start up messages
#define PIC32_MAC_DEBUG_MESSAGES    1

// trace/debug packet allocation
#define PIC32_NET_ALLOC_TRACE       0

// trace/debug task creation
#define PIC32_TASK_CREATE_TRACE     0

// debug check the ipBUFFER_PADDING offset
#define PIC32_DEBUG_PADDING_OFFSET  0

// RX packets statistics
#define PIC32_MAC_RX_STATS          1


/*The below configurations should be set by the user*/

/* MAC Address */
#define configMAC_ADDR0  0x00
#define configMAC_ADDR1  0x04
#define configMAC_ADDR2  0x25
#define configMAC_ADDR3  0x1C
#define configMAC_ADDR4  0xA0
#define configMAC_ADDR5  0x02

/* Default IP address configuration.  Used in ipconfigUSE_DHCP is set to 0, or
 * ipconfigUSE_DHCP is set to 1 but a DNS server cannot be contacted. */
#define configIP_ADDR0            192
#define configIP_ADDR1            168
#define configIP_ADDR2            100
#define configIP_ADDR3            11

/* Default netmask configuration.  Used in ipconfigUSE_DHCP is set to 0, or
 * ipconfigUSE_DHCP is set to 1 but a DNS server cannot be contacted. */
#define configNET_MASK0           255
#define configNET_MASK1           255
#define configNET_MASK2           255
#define configNET_MASK3           0

/* Default gateway IP address configuration.  Used in ipconfigUSE_DHCP is set to
 * 0, or ipconfigUSE_DHCP is set to 1 but a DNS server cannot be contacted. */
#define configGATEWAY_ADDR0       192
#define configGATEWAY_ADDR1       168
#define configGATEWAY_ADDR2       100
#define configGATEWAY_ADDR3       1

/* Default DNS server configuration.  OpenDNS addresses are 208.67.222.222 and
 * 208.67.220.220.  Used in ipconfigUSE_DHCP is set to 0, or ipconfigUSE_DHCP is
 * set to 1 but a DNS server cannot be contacted.*/
#define configDNS_SERVER_ADDR0    208
#define configDNS_SERVER_ADDR1    67
#define configDNS_SERVER_ADDR2    222
#define configDNS_SERVER_ADDR3    222

#endif  // _PIC32_NETWORKCONFIG_H_

