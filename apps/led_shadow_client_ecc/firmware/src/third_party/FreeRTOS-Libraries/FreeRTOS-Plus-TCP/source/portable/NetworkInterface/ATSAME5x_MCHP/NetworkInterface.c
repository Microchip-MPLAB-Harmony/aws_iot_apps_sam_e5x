/*
 * FreeRTOS+TCP V4.2.2
 * Copyright (C) 2022 Amazon.com, Inc. or its affiliates.  All Rights Reserved.
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * http://aws.amazon.com/freertos
 * http://www.FreeRTOS.org
 */

/*****************************************************************************
* Note: This file is Not! to be used as is. The purpose of this file is to provide
* a template for writing a network interface. Each network interface will have to provide
* concrete implementations of the functions in this file.
*
* See the following URL for an explanation of this file and its functions:
* https://freertos.org/FreeRTOS-Plus/FreeRTOS_Plus_TCP/Embedded_Ethernet_Porting.html
*
*****************************************************************************/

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

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "list.h"

/* FreeRTOS+TCP includes. */
#include "FreeRTOS_IP.h"

#include "NetworkInterface.h"
#include "NetworkConfig.h"

/* If ipconfigETHERNET_DRIVER_FILTERS_FRAME_TYPES is set to 1, then the Ethernet
 * driver will filter incoming packets and only pass the stack those packets it
 * considers need processing. */
#if ( ipconfigETHERNET_DRIVER_FILTERS_FRAME_TYPES == 0 )
    #define ipCONSIDER_FRAME_FOR_PROCESSING( pucEthernetBuffer )    eProcessBuffer
#else
    #define ipCONSIDER_FRAME_FOR_PROCESSING( pucEthernetBuffer )    eConsiderFrameForProcessing( ( pucEthernetBuffer ) )
#endif

/* H3 local definitions and data */

#include "configuration.h"
#include "system/console/sys_console.h"
#include "system/debug/sys_debug.h"
#include "system/command/sys_command.h"

#define TCPIP_STACK_USE_EXTERNAL_HEAP

#include "tcpip/tcpip.h"
#include "tcpip/src/tcpip_private.h"
#include "tcpip/src/link_list.h"

#include "driver/gmac/drv_gmac.h"
#include "driver/miim/drv_miim.h"
#include "driver/ethphy/drv_ethphy.h"
#include "driver/ethphy/drv_extphy_ksz8091.h"

typedef enum
{
    PIC32_MAC_EVENT_INIT_NONE = 0x000,      /* no event/invalid */

    PIC32_MAC_EVENT_INIT_DONE = 0x001,      /* initialization done event */
    PIC32_MAC_EVENT_TIMEOUT = 0x002,        /* periodic timeout event */
    PIC32_MAC_EVENT_IF_PENDING = 0x004,     /* an interface event signal: RX, TX, errors. etc. */
} PIC32_MAC_EVENT_TYPE;

typedef enum
{
    eMACInit,                               /* Must initialise MAC. */
    eMACPass,                               /* Initialisation was successful. */
    eMACFailed,                             /* Initialisation failed. */
} eMAC_INIT_STATUS_TYPE;

static TCPIP_STACK_HEAP_HANDLE macHeapHandle;

static const TCPIP_MAC_OBJECT * macObject; /* the one and only MAC object; */

static SYS_MODULE_OBJ macObjHandle;        /* the MAC object instance, obtained at initialization */
static TCPIP_MAC_HANDLE macCliHandle;      /* client handle */
static volatile SYS_STATUS macObjStatus;   /* current MAC status */

static TaskHandle_t macTaskHandle;

static TimerHandle_t macTmrHandle;

static struct xNetworkInterface * xMacNetInterface = NULL;  // the network interface we use 


static bool macLinkStatus;              /* true if link is ON */

static uint32_t macOffsetMask;
static int16_t  gapDcptOffset;

static eMAC_INIT_STATUS_TYPE xMacInitStatus = eMACInit;

/* local prototypes */
static bool StartInitMac( struct xNetworkInterface * pxInterface );

static void StartInitCleanup( void );

static void SetMacCtrl( TCPIP_MAC_MODULE_CTRL * pMacCtrl );

static bool MacSyncFunction( void * synchHandle, TCPIP_MAC_SYNCH_REQUEST req );

/* the PIC32 MAC task function */
static void MacHandlerTask( void * params );

/* MAC interrupt event function */
static void MAC_EventFunction( TCPIP_MAC_EVENT event, const void * eventParam );

/* timer callback for link maintenance, etc; */
static void MacTmrCallback( TimerHandle_t xTimer );

/* MAC RX packets functions */
static void MacRxPackets( void );
static void MacProcessRxPacket( TCPIP_MAC_PACKET * pRxPkt );


static TCPIP_MAC_PACKET * PIC32_MacPacketAllocate( uint16_t pktLen, uint16_t segLoadLen, TCPIP_MAC_PACKET_FLAGS flags );

static uint8_t * PIC32_PktAlloc( uint16_t pktLen, uint16_t segLoadLen, TCPIP_MAC_PACKET_ACK_FUNC ackF, TCPIP_MAC_PACKET ** pPtrPkt );

static void PIC32_MacAssociate( TCPIP_MAC_PACKET * pRxPkt, NetworkBufferDescriptor_t * pxBufferDescriptor, size_t pktLength );

static void PIC32_MacPacketAcknowledge( TCPIP_MAC_PACKET * pPkt, const void * param );

static void PIC32_MacPacketOrphan( TCPIP_MAC_PACKET * pPkt );

static void * _malloc( size_t nBytes )
{
    return pvPortMalloc( nBytes );
}

static void * _calloc( size_t nElems, size_t elemSize )
{
    size_t nBytes = nElems * elemSize;

    void * ptr = pvPortMalloc( nBytes );

    if( ptr != 0 )
    {
        memset( ptr, 0, nBytes );
    }

    return ptr;
}

static void _free( void * pBuff )
{
    vPortFree( pBuff );
}

// BufferAllocation_2.c:: interface functions
uint8_t * PIC32_NetworkBufferAllocate( size_t reqLength, NetworkBufferDescriptor_t * pxDcpt );
void PIC32_SetBuffNetDescriptor(NetworkBufferDescriptor_t* pxDcpt);
void PIC32_NetworkBufferFree( uint8_t * pNetworkBuffer );

const DRV_GMAC_RXQUE_FILTER_INIT DRV_GMAC_Rx_Filt_Init =
{ 
    .type1FiltCount = TCPIP_GMAC_SCREEN1_COUNT_QUE,
    .type2FiltCount = TCPIP_GMAC_SCREEN2_COUNT_QUE,
};

// network configuration data
const TCPIP_NETWORK_CONFIG __attribute__((unused))  TCPIP_HOSTS_CONFIGURATION[] =
{
    /*** Network Configuration Index 0 ***/
    {
        TCPIP_NETWORK_DEFAULT_INTERFACE_NAME_IDX0,       // interface
        TCPIP_NETWORK_DEFAULT_HOST_NAME_IDX0,            // hostName
        TCPIP_NETWORK_DEFAULT_MAC_ADDR_IDX0,             // macAddr
        TCPIP_NETWORK_DEFAULT_IP_ADDRESS_IDX0,           // ipAddr
        TCPIP_NETWORK_DEFAULT_IP_MASK_IDX0,              // ipMask
        TCPIP_NETWORK_DEFAULT_GATEWAY_IDX0,              // gateway
        TCPIP_NETWORK_DEFAULT_DNS_IDX0,                  // priDNS
        TCPIP_NETWORK_DEFAULT_SECOND_DNS_IDX0,           // secondDNS
        TCPIP_NETWORK_DEFAULT_POWER_MODE_IDX0,           // powerMode
        TCPIP_NETWORK_DEFAULT_INTERFACE_FLAGS_IDX0,      // startFlags
       &TCPIP_NETWORK_DEFAULT_MAC_DRIVER_IDX0,           // pMacObject
    },
};


/* make sure we're running with external heap! Redirect to FreeRTOS. */
#if !defined( TCPIP_STACK_USE_EXTERNAL_HEAP ) || defined( TCPIP_STACK_USE_INTERNAL_HEAP ) || defined( TCPIP_STACK_USE_INTERNAL_HEAP_POOL )
#error "TCPIP_STACK_USE_EXTERNAL_HEAP should be defined for this project!"
#endif

static const TCPIP_STACK_HEAP_EXTERNAL_CONFIG tcpipHeapConfig =
{
    .heapType   = TCPIP_STACK_HEAP_TYPE_EXTERNAL,
    .heapFlags  = TCPIP_STACK_HEAP_FLAG_ALLOC_UNCACHED | TCPIP_STACK_HEAP_FLAG_NO_MTHREAD_SYNC,
    .heapUsage  = TCPIP_STACK_HEAP_USE_DEFAULT,
    .malloc_fnc = _malloc,
    .calloc_fnc = _calloc,
    .free_fnc   = _free,
};


// debugging
#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
static void PIC32_Command_MacInfo( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv );
static void PIC32_Command_NetInfo( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv );
static void PIC32_Command_Discard( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv );
#if (PIC32_MAC_RX_STATS != 0)
static void PIC32_Command_Stat( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv );
#endif  // (PIC32_MAC_RX_STATS != 0)

#endif /* (PIC32_MAC_DEBUG_COMMANDS != 0) */

#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
static int pic32ForceRxDiscard = 0;     // force discarding the incoming packets
static const SYS_CMD_DESCRIPTOR macCmdTbl[] =
{
#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
    { "macinfo",    PIC32_Command_MacInfo,   ": Check MAC statistics" },
    { "netinfo",    PIC32_Command_NetInfo,   ": Net info"              },
    { "rxdiscard", PIC32_Command_Discard,   ": Discard"              },
#if (PIC32_MAC_RX_STATS != 0)
    { "netstat",    PIC32_Command_Stat,     ": Stats"              },
#endif  // (PIC32_MAC_RX_STATS != 0)
#endif  // ( PIC32_MAC_DEBUG_COMMANDS != 0 )
};
#endif  // ( PIC32_MAC_DEBUG_COMMANDS != 0 ) || (PIC32_FLASH_PKCS_COMMANDS != 0)

#if (PIC32_MAC_DEBUG != 0)
BaseType_t PIC32_NetIfInitialize( struct xNetworkInterface * pxInterface );
BaseType_t PIC32_NetIfOutput( struct xNetworkInterface * pxInterface, NetworkBufferDescriptor_t * const pxDescriptor, BaseType_t xReleaseAfterSend );

static void DbgCheck_NetInterface(struct xNetworkInterface * pxInterface)
{
    configASSERT(pxInterface->pfInitialise == &PIC32_NetIfInitialize && pxInterface->pfOutput == &PIC32_NetIfOutput);
}
#else
#define DbgCheck_NetInterface(pxInterface)
#endif  // (PIC32_MAC_DEBUG != 0)

#if (PIC32_NET_ALLOC_TRACE != 0)
static void DbgTrace_NetBufferAlloc(uint8_t* pBuffer, NetworkBufferDescriptor_t* pxDcpt, TCPIP_MAC_PACKET* pNewPkt);
#else
#define DbgTrace_NetBufferAlloc(pBuffer, pxDcpt, pNewPkt)
#endif  // (PIC32_NET_ALLOC_TRACE != 0)

/* FreeRTOS implementation functions */

// AKA BaseType_t xGetPhyLinkStatus( struct xNetworkInterface * pxInterface )
BaseType_t PIC32_LinkStatus( struct xNetworkInterface * pxInterface )
{
    DbgCheck_NetInterface(pxInterface);
    return macLinkStatus == true ? pdPASS : pdFAIL;
}

// AKA BaseType_t xNetworkInterfaceInitialise( struct xNetworkInterface * pxInterface )
BaseType_t PIC32_NetIfInitialize( struct xNetworkInterface * pxInterface )
{
    BaseType_t xResult;

    DbgCheck_NetInterface(pxInterface);
    if( xMacInitStatus == eMACInit )
    {
        /* This is the first time this function is called. */
        if( StartInitMac(pxInterface) != false )
        {
            /* Indicate that the MAC initialisation succeeded. */
            xMacInitStatus = eMACPass;
        }
        else
        {
            xMacInitStatus = eMACFailed;
        }
    }

    if( xMacInitStatus == eMACPass )
    {
        xResult = PIC32_LinkStatus(pxInterface);
    }
    else
    {
        xResult = pdFAIL;
    }

#if ( PIC32_MAC_DEBUG_MESSAGES != 0 )
    SYS_CONSOLE_PRINT( "PIC32_NetIfInitialize: %d %d\r\n", ( int ) xMacInitStatus, ( int ) xResult );
#endif /* (PIC32_MAC_DEBUG_MESSAGES != 0) */

    return xResult;
}

// AKA BaseType_t xNetworkInterfaceOutput( struct xNetworkInterface * pxInterface, NetworkBufferDescriptor_t * const pxNetworkBuffer, BaseType_t xReleaseAfterSend )
BaseType_t PIC32_NetIfOutput( struct xNetworkInterface * pxInterface, NetworkBufferDescriptor_t * const pxDescriptor, BaseType_t xReleaseAfterSend )
{
    TCPIP_MAC_RES macRes;

    BaseType_t retRes = pdFALSE;

    DbgCheck_NetInterface(pxInterface);

    if( ( pxDescriptor != 0 ) && ( pxDescriptor->pucEthernetBuffer != 0 ) && ( pxDescriptor->xDataLength != 0 ) )
    {
        // restore the TCPIP_MAC_PACKET from the packet buffer 
        extern uint32_t macOffsetMask;
        uint8_t* segLoad = pxDescriptor->pucEthernetBuffer;
        uint8_t* segBuffer = (uint8_t*)((uint32_t)segLoad & macOffsetMask);
        TCPIP_MAC_SEGMENT_GAP_DCPT* pGap = (TCPIP_MAC_SEGMENT_GAP_DCPT*)(segBuffer + gapDcptOffset);
        configASSERT( ( ( uint32_t ) pGap & ( sizeof( uint32_t ) - 1 ) ) == 0 );
        TCPIP_MAC_PACKET* pTxPkt = pGap->segmentPktPtr;
        configASSERT( pTxPkt != 0 );


        /* prepare the packet for transmission */
        /* set the correct data length: */
        configASSERT( pTxPkt->pDSeg->segSize >= pTxPkt->pDSeg->segLen );
        pTxPkt->pDSeg->segLen = pxDescriptor->xDataLength;
        pTxPkt->next = 0; /* unlink it */
        macRes = ( macObject->MAC_PacketTx )( macCliHandle, pTxPkt );

        if( macRes >= 0 )
        {
            retRes = pdTRUE;
            pxDescriptor->pucEthernetBuffer = 0; /* it will be released by the MAC driver once it's transmitted */
            iptraceNETWORK_INTERFACE_TRANSMIT();
        }

        /* else same error occurred; this normally should not happen! But the buffer is left in there so it shold be freed! */

        /* The buffer has been sent so can be released. */
        if( xReleaseAfterSend != pdFALSE )
        {
            vReleaseNetworkBufferAndDescriptor( pxDescriptor );
        }
    }

    return retRes;
}

struct xNetworkInterface * pxFillInterfaceDescriptor( BaseType_t xEMACIndex, struct xNetworkInterface * pxInterface )
{
    if (pxInterface == NULL)
    {
        return NULL;
    }

    memset( pxInterface, '\0', sizeof( *pxInterface ) );
    // Fill in the network interface descriptor with the appropriate details
    pxInterface->pcName = "eth0"; // Name of the interface
    pxInterface->pvArgument = (void *)xEMACIndex; // Argument to pass to the interface functions
    pxInterface->pfInitialise = &PIC32_NetIfInitialize; // Function to initialize the interface
    pxInterface->pfOutput = &PIC32_NetIfOutput; // Function to send data
    pxInterface->pfGetPhyLinkStatus = &PIC32_LinkStatus; // Function to get the PHY link status
    pxInterface->pfAddAllowedMAC = NULL;
    pxInterface->pfRemoveAllowedMAC = NULL;

    FreeRTOS_AddNetworkInterface( pxInterface );
    return pxInterface;
}


// Local H3 functionality
//
const void * const PIC32_GetMacConfigData( void )
{
    extern const TCPIP_MODULE_MAC_PIC32C_CONFIG tcpipGMACInitData;
    return &tcpipGMACInitData;
}

static bool StartInitMac( struct xNetworkInterface * pxInterface )
{
    TCPIP_MAC_MODULE_CTRL macCtrl;
    EventBits_t evBits;

    DbgCheck_NetInterface(pxInterface);

    /* perform some initialization of all variables so that we can cleanup what failed */
    /* if something failed, the routine will be called again and again by FreeRTOS! */
    macHeapHandle = 0;
    macObjHandle = 0;
    macCliHandle = 0;
    macTmrHandle = 0;
    macTaskHandle = 0;
    macObject = TCPIP_HOSTS_CONFIGURATION[ 0 ].pMacObject; /* the MAC object we use */
    macObjStatus = SYS_STATUS_UNINITIALIZED;
    macLinkStatus = false;

    int netUpFail = 0;

    while( true )
    {
        /* start the allocator */
        macHeapHandle = TCPIP_HEAP_CreateExternal(&tcpipHeapConfig, 0 );

        if( macHeapHandle == 0 )
        {
            netUpFail = 1;
            break;
        }

        if( TCPIP_PKT_Initialize( macHeapHandle, 0, 0 ) == false )
        {
            netUpFail = 2;
            break;
        }

        // moduleInit.sys.powerState = SYS_MODULE_POWER_RUN_FULL;

        /* Initialize the MAC. MAC address is defined to 0x000000000000 in
         * FreeRTOSConfig.h and therefore it will be initialized to the
         * factory programmed MAC address. */
        SetMacCtrl( &macCtrl );
        /* Set the mac address in the FreeRTOS+TCP stack. */
        FreeRTOS_UpdateMACAddress( macCtrl.ifPhyAddress.v );

        TCPIP_MAC_INIT macInit =
        {
            .moduleInit = { 0},
            .macControl = &macCtrl,
            .moduleData = PIC32_GetMacConfigData(),
        };


        macObjHandle = ( macObject->MAC_Initialize )( TCPIP_MODULE_MAC_PIC32C, &macInit.moduleInit );

        if( macObjHandle == SYS_MODULE_OBJ_INVALID )
        {
            macObjHandle = 0;
            netUpFail = 4;
            break;
        }

        /* open the MAC */
        macCliHandle = ( macObject->MAC_Open )( TCPIP_MODULE_MAC_PIC32C, DRV_IO_INTENT_READWRITE );

        if( macCliHandle == DRV_HANDLE_INVALID )
        {
            macCliHandle = 0;
            netUpFail = 5;
            break;
        }

        if( !( macObject->MAC_EventMaskSet )( macCliHandle, ( TCPIP_MAC_EV_RX_DONE | TCPIP_MAC_EV_TX_DONE | TCPIP_MAC_EV_RXTX_ERRORS ), true ) )
        {
            netUpFail = 6;
            break;
        }

        /* completed the MAC initialization */
        /* continue the initialization */
        macTmrHandle = xTimerCreate( PIC32_MAC_TIMER_NAME, PIC32_MAC_TIMER_PERIOD, pdTRUE, 0, MacTmrCallback );

        if( ( macTmrHandle == 0 ) || ( xTimerStart( macTmrHandle, 0 ) != pdPASS ) )
        {
            netUpFail = 8;
            break;
        }

        /* spawn the PIC32 MAC task function */
        /* and wait for its event signal */
        macObjStatus = SYS_STATUS_BUSY;

        if( xTaskCreate( MacHandlerTask, PIC32_MAC_TASK_NAME, PIC32_MAC_TASK_STACK_SIZE, xTaskGetCurrentTaskHandle(), PIC32_MAC_TASK_PRI, &macTaskHandle ) != pdPASS )
        { /* failed */
            netUpFail = 9;
            break;
        }

        xTaskNotifyWait( PIC32_MAC_EVENT_INIT_DONE, PIC32_MAC_EVENT_INIT_DONE, &evBits, PIC32_MAC_INIT_TIMEOUT );

        if( ( evBits & PIC32_MAC_EVENT_INIT_DONE ) == 0 )
        { /* timed out */
            netUpFail = 10;
            break;
        }

        if( macObjStatus != SYS_STATUS_READY )
        { /* failed somehow ??? */
            netUpFail = 11;
            break;
        }

        xMacNetInterface = pxInterface; 
        netUpFail = 0;
        break;
    }

    if( netUpFail == 0 )
    {
#if ( PIC32_MAC_DEBUG_MESSAGES != 0 )
        SYS_CONSOLE_MESSAGE( " MAC Init success!\r\n" );
#endif /* (PIC32_MAC_DEBUG_MESSAGES != 0) */

#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
        /* create command group */
        if( !SYS_CMD_ADDGRP( macCmdTbl, sizeof( macCmdTbl ) / sizeof( *macCmdTbl ), "mac", ": mac commands" ) )
        {
            SYS_CONSOLE_MESSAGE( "Failed to create MAC Commands\r\n" );
        }
#endif /* (PIC32_MAC_DEBUG_COMMANDS != 0) */

        return true;
    }
    else
    {
        SYS_CONSOLE_PRINT( "MAC Init failed: %d macObjStatus = %d!\r\n", netUpFail, macObjStatus );
        StartInitCleanup();
        return false;
    }
}

static void StartInitCleanup( void )
{
    if( macHeapHandle != 0 )
    {
        TCPIP_HEAP_Delete( macHeapHandle );
        macHeapHandle = 0;
    }

    if( macObjHandle != 0 )
    {
#if(TCPIP_STACK_MAC_DOWN_OPERATION != 0)
        ( macObject->MAC_Deinitialize )( macObjHandle );
#else
        macObjHandle = 0;
#endif
    }

    if( macTmrHandle != 0 )
    {
        xTimerDelete( macTmrHandle, portMAX_DELAY );
        macTmrHandle = 0;
    }

    if( macTaskHandle != 0 )
    {
        vTaskDelete( macTaskHandle );
        macTaskHandle = 0;
    }

    xMacNetInterface = NULL;
}

static void SetMacCtrl( TCPIP_MAC_MODULE_CTRL * pMacCtrl )
{
    TCPIP_MAC_ADDR macAdd;
    uint8_t unsetMACAddr[ 6 ] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };     /* not set MAC address */

    (void) memset(pMacCtrl, 0, sizeof(*pMacCtrl));    
    pMacCtrl->nIfs = 1;

    pMacCtrl->mallocF = TCPIP_HEAP_MallocOutline;
    pMacCtrl->callocF = TCPIP_HEAP_CallocOutline;
    pMacCtrl->freeF = TCPIP_HEAP_FreeOutline;
    pMacCtrl->memH = macHeapHandle;


    pMacCtrl->pktAllocF = PIC32_MacPacketAllocate;
    pMacCtrl->pktFreeF = F_TCPIP_PKT_PacketFree;
    pMacCtrl->pktAckF = F_TCPIP_PKT_PacketAcknowledge;

    pMacCtrl->synchF = MacSyncFunction;

    pMacCtrl->eventF = MAC_EventFunction;
    pMacCtrl->eventParam = 0;

    pMacCtrl->netIx = 0;
    gapDcptOffset = TCPIP_PKT_GapDcptOffset();
    pMacCtrl->gapDcptOffset = gapDcptOffset;
    pMacCtrl->gapDcptSize = TCPIP_PKT_GapDcptSize();
    
    pMacCtrl->macAction = TCPIP_MAC_ACTION_INIT;
    pMacCtrl->powerMode = TCPIP_MAC_POWER_FULL;

    macAdd.v[ 0 ] = configMAC_ADDR0;
    macAdd.v[ 1 ] = configMAC_ADDR1;
    macAdd.v[ 2 ] = configMAC_ADDR2;
    macAdd.v[ 3 ] = configMAC_ADDR3;
    macAdd.v[ 4 ] = configMAC_ADDR4;
    macAdd.v[ 5 ] = configMAC_ADDR5;

    if( memcmp( macAdd.v, unsetMACAddr, sizeof( unsetMACAddr ) ) == 0 )
    { /* if unspecified we use the system config address */
        TCPIP_Helper_StringToMACAddress(TCPIP_NETWORK_DEFAULT_MAC_ADDR_IDX0, pMacCtrl->ifPhyAddress.v);
    }
    else
    { /* use the config suggested one */
        memcpy( pMacCtrl->ifPhyAddress.v, macAdd.v, sizeof( macAdd ) );
    }

    pMacCtrl->controlFlags = (uint16_t)TCPIP_MAC_CONTROL_PAYLOAD_OFFSET_2;
    macOffsetMask = 0xfffffffcU;   // always use TCPIP_MAC_CONTROL_PAYLOAD_OFFSET_2 

}

static bool MacSyncFunction( void * synchHandle,
        TCPIP_MAC_SYNCH_REQUEST req )
{
    switch( req )
    {
        case TCPIP_MAC_SYNCH_REQUEST_OBJ_CREATE:
            vSemaphoreCreateBinary( *( SemaphoreHandle_t * ) synchHandle );

            return ( *( SemaphoreHandle_t * ) synchHandle == NULL ) ? false : true;

        case TCPIP_MAC_SYNCH_REQUEST_OBJ_DELETE:
            vSemaphoreDelete( *( SemaphoreHandle_t * ) synchHandle );
            *( SemaphoreHandle_t * ) synchHandle = NULL;

            return true;

        case TCPIP_MAC_SYNCH_REQUEST_OBJ_LOCK:

            return ( xSemaphoreTake( *( SemaphoreHandle_t * ) synchHandle, portMAX_DELAY ) == pdTRUE ) ? true : false;

        case TCPIP_MAC_SYNCH_REQUEST_OBJ_UNLOCK:

            return ( xSemaphoreGive( *( SemaphoreHandle_t * ) synchHandle ) == pdTRUE ) ? true : false;

        case TCPIP_MAC_SYNCH_REQUEST_CRIT_ENTER:
            vTaskSuspendAll();

            return true;

        case TCPIP_MAC_SYNCH_REQUEST_CRIT_LEAVE:
            xTaskResumeAll();

            return true;

        default:

            return false;
    }
}

static void MacHandlerTask( void * params )
{
    EventBits_t evBits;

    /* perform the MAC initialization */
    while( macObjStatus == SYS_STATUS_BUSY )
    {
        /* process the underlying MAC module tasks */
        ( macObject->MAC_Tasks )( macObjHandle );

        SYS_STATUS macStatus = ( macObject->MAC_Status )( macObjHandle );

        if( macStatus == SYS_STATUS_BUSY )
        { /* still pending */
            vTaskDelay( PIC32_MAC_TASK_INIT_PENDING_DELAY );
        }
        else
        { /* completed ...somehow */
            macObjStatus = macStatus;

            xTaskNotify( ( TaskHandle_t ) params, PIC32_MAC_EVENT_INIT_DONE, eSetBits );

            if( macStatus != SYS_STATUS_READY )
            { /* failed miserably */
                vTaskDelete( 0 );
            }

            /* done, up and running */
        }
    }

    while( true )
    {
        xTaskNotifyWait( PIC32_MAC_EVENT_TIMEOUT | PIC32_MAC_EVENT_IF_PENDING, PIC32_MAC_EVENT_TIMEOUT | PIC32_MAC_EVENT_IF_PENDING, &evBits, portMAX_DELAY );

        if( ( evBits & PIC32_MAC_EVENT_TIMEOUT ) != 0 )
        {                                                                       /* timeout occurred... */
            ( macObject->MAC_Tasks )( macObjHandle );
            bool linkCurr = ( macObject->MAC_LinkCheck )( macCliHandle ); /* check link status */

            if( macLinkStatus != linkCurr )
            { /* link status changed; link event should be fired */
#if ( PIC32_MAC_DEBUG_MESSAGES != 0 )
                SYS_CONSOLE_PRINT( " MAC link: %s!\r\n", linkCurr ? "ON" : "OFF" );
#endif /* (PIC32_MAC_DEBUG_MESSAGES != 0) */
                IPStackEvent_t xLinkEvent;
                xLinkEvent.eEventType = eNetworkDownEvent;
                xLinkEvent.pvData = xMacNetInterface;
                /* Send the link down event to the TCP/IP stack */
                xSendEventStructToIPTask( &xLinkEvent, 0 );

                macLinkStatus = linkCurr;
            }
        }

        if( ( evBits & PIC32_MAC_EVENT_IF_PENDING ) != 0 )
        { /* IF events signal */
            TCPIP_MAC_EVENT activeEvents = ( macObject->MAC_EventPendingGet )( macCliHandle );

            if( activeEvents != TCPIP_MAC_EV_NONE )
            {
                /* acknowledge the events */
                ( macObject->MAC_EventAcknowledge )( macCliHandle, activeEvents );

                /* check for RX */
                if( ( activeEvents & ( TCPIP_MAC_EV_RX_DONE | TCPIP_MAC_EV_RX_OVFLOW | TCPIP_MAC_EV_RX_BUFNA ) ) != 0 )
                { /* RX packets available */
                    MacRxPackets();
                }

                /* call the driver process function; */
                /* PIC32 driver requests it through TCPIP_MAC_ParametersGet() which is bypassed here! */
                ( macObject->MAC_Process )( macCliHandle );
            }
        }

        /* do what you have to do and then wait for another event... */
    }
}

static void MacTmrCallback( TimerHandle_t xTimer )
{
    if(macTaskHandle)
    {
        xTaskNotify( macTaskHandle, PIC32_MAC_EVENT_TIMEOUT, eSetBits );
    }
}

/* MAC interrupt event function */
/* MAC signals an event, probably from within ISR */
/* we care just for RX related events */
static void MAC_EventFunction( TCPIP_MAC_EVENT event, const void * eventParam )
{
    BaseType_t xHigherPriorityTaskWoken;

    if( ( event & ( TCPIP_MAC_EV_RX_DONE | TCPIP_MAC_EV_TX_DONE | TCPIP_MAC_EV_RXTX_ERRORS ) ) != 0 )
    {
        xHigherPriorityTaskWoken = pdFALSE;
        xTaskNotifyFromISR( macTaskHandle, PIC32_MAC_EVENT_IF_PENDING, eSetBits, &xHigherPriorityTaskWoken );

        if( xHigherPriorityTaskWoken )
        {
            portEND_SWITCHING_ISR( xHigherPriorityTaskWoken );
        }
    }
}

/* receive packets from the MAC driver */
static void MacRxPackets( void )
{
    TCPIP_MAC_PACKET * pRxPkt;

    /* get all the new MAC packets */
    while( ( pRxPkt = ( macObject->MAC_PacketRx )( macCliHandle, 0, 0 ) ) != 0 )
    {
        MacProcessRxPacket( pRxPkt );
    }
}

#if (PIC32_MAC_RX_STATS != 0)
uint32_t    rxPktMultiSeg = 0;
uint32_t    rxPktNotConsider = 0;
uint32_t    rxPktNoBuffer = 0;
uint32_t    rxPktEventFail = 0;
uint32_t    rxPktOk = 0;
uint32_t    rxPktOrphan = 0;
uint32_t    rxPktDiscard = 0;

static void PIC32_StatInc_MSeg(void)
{
    rxPktMultiSeg++;
}
static void PIC32_StatInc_NotConsider(void)
{
    rxPktNotConsider++;
}
static void PIC32_StatInc_NoBuff(void)
{
    rxPktNoBuffer++;
}
static void PIC32_StatInc_EvFail(void)
{
    rxPktEventFail++;
}
static void PIC32_StatInc_PktOk(void)
{
    rxPktOk++;
}
static void PIC32_StatInc_Orphan(void)
{
    rxPktOrphan++;
}
static void PIC32_StatInc_Discard(void)
{
    rxPktDiscard++;
}
#else
#define PIC32_StatInc_MSeg()
#define PIC32_StatInc_NotConsider()
#define PIC32_StatInc_NoBuff()
#define PIC32_StatInc_EvFail()
#define PIC32_StatInc_PktOk()
#define PIC32_StatInc_Orphan()
#define PIC32_StatInc_Discard()
#endif  // (PIC32_MAC_RX_STATS != 0)

static void MacProcessRxPacket( TCPIP_MAC_PACKET * pRxPkt )
{
    bool pktSuccess, pktLost;
    size_t pktLength;
    TCPIP_MAC_DATA_SEGMENT * pSeg;
    uint8_t * pPktBuff;
    NetworkBufferDescriptor_t * pxBufferDescriptor;
    IPStackEvent_t xRxEvent;

    pxBufferDescriptor = 0;
    pktSuccess = pktLost = false;

    while( true )
    {
#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
        if(pic32ForceRxDiscard != 0)
        {
            PIC32_StatInc_Discard();
            break;
        }
#endif  // ( PIC32_MAC_DEBUG_COMMANDS != 0 )
        // regular processing
        pktLength = 0;
        int nSegs = 0;
        pSeg = pRxPkt->pDSeg;
        pPktBuff = pSeg->segLoad;

        /* calculate the packet size */
        do
        {
            pktLength += pSeg->segLen;
            pSeg = pSeg->next;
            nSegs++;
        } while( pSeg != 0 );

        if( nSegs > 1 )
        { /* no support in FreeRTOS for multi segment packets! */
            PIC32_StatInc_MSeg();
            break;
        }

        /* sizeof(TCPIP_MAC_ETHERNET_HEADER) is subtracted by the driver */
        /* but FreeRTOS needs the whole frame! */
        pktLength += sizeof( TCPIP_MAC_ETHERNET_HEADER );

        if( eConsiderFrameForProcessing( pPktBuff ) != eProcessBuffer )
        {
            PIC32_StatInc_NotConsider();
            break;
        }

        /* get the network descriptor (no data buffer) to hold this packet */
        pxBufferDescriptor = pxGetNetworkBufferWithDescriptor( 0, 0 );

        if( pxBufferDescriptor == 0 )
        {
            PIC32_StatInc_NoBuff();
            pktLost = true;
            break;
        }

        PIC32_MacAssociate( pRxPkt, pxBufferDescriptor, pktLength );

        xRxEvent.eEventType = eNetworkRxEvent;
        xRxEvent.pvData = ( void * ) pxBufferDescriptor;

        /* Send the data to the TCP/IP stack */
        if( xSendEventStructToIPTask( &xRxEvent, 0 ) == pdFALSE )
        { /* failed */
            PIC32_StatInc_EvFail();
            pktLost = true;
        }
        else
        { /* success */
            PIC32_StatInc_PktOk();
            pktSuccess = true;
            iptraceNETWORK_INTERFACE_RECEIVE();
        }

        break;
    }

    if( !pktSuccess )
    { /* smth went wrong; nothing sent to the */
        if( pxBufferDescriptor != 0 )
        {
            pxBufferDescriptor->pucEthernetBuffer = 0;
            vReleaseNetworkBufferAndDescriptor( pxBufferDescriptor );
        }

        if( pktLost )
        {
            iptraceETHERNET_RX_EVENT_LOST();
        }

        /* acknowledge the packet to the MAC driver */
        if( pRxPkt->ackFunc )
        {
            ( *pRxPkt->ackFunc )( pRxPkt, pRxPkt->ackParam );
        }
        else
        {
            PIC32_StatInc_Orphan();
            PIC32_MacPacketOrphan( pRxPkt );
        }
    }
}




/* standard PIC32 MAC allocation function for a MAC packet */
/* this packet saves room for the FreeRTOS network descriptor */
/* at the beginning of the data buffer */
/* see PIC32_NetworkBufferAllocate */
/* Note: flags parameter is ignored since that's used in the Harmony stack only */
TCPIP_MAC_PACKET * PIC32_MacPacketAllocate( uint16_t pktLen, uint16_t segLoadLen, TCPIP_MAC_PACKET_FLAGS flags )
{
    TCPIP_MAC_PACKET * pPkt;

    PIC32_PktAlloc( pktLen, segLoadLen, 0, &pPkt );

    return pPkt;
}

/* allocates a MAC packet that holds a data buffer that can be used by both: */
/*  - the FreeRTOSIP (NetworkBufferDescriptor_t->pucEthernetBuffer) */
/*  - the Harmony MAC driver: TCPIP_MAC_PACKET->pDSeg->segLoad */
/* Standard packet allocation is used */
/* NOTE: segLoadLen should NOT include: the sizeof(TCPIP_MAC_ETHERNET_HEADER) */
/*       This is added by the MAC packet allocation! */
static uint8_t * PIC32_PktAlloc( uint16_t pktLen, uint16_t segLoadLen, TCPIP_MAC_PACKET_ACK_FUNC ackF, TCPIP_MAC_PACKET ** pPtrPkt )
{
    uint8_t * pBuff = 0;

    /* allocate standard packet */
    TCPIP_MAC_PACKET * pPkt = TCPIP_PKT_PacketAlloc( pktLen, segLoadLen, 0 );

    /* update the MAC packet */
    if( pPkt != 0 )
    {
        pBuff = pPkt->pDSeg->segLoad;
        pPkt->ackFunc = ackF;
        pPkt->ackParam = 0;
    }

    if( pPtrPkt != 0 )
    {
        *pPtrPkt = pPkt;
    }

    return pBuff;
}

/* standard PIC32 MAC packet acknowledgment */
/* function called once MAC is done with it */
static void PIC32_MacPacketAcknowledge( TCPIP_MAC_PACKET * pPkt, const void * param )
{
    configASSERT( ( pPkt != 0 ) );

    TCPIP_PKT_PacketFree( pPkt );
}

// helper to store the FreeRTOS network descriptor pointer in the MAC packet
// currently is stored in the pDSeg->segClientData32
static __inline__ void __attribute__((always_inline)) PIC32_SetPktNetDescriptor(TCPIP_MAC_PACKET* pPkt, NetworkBufferDescriptor_t* pxDcpt) 
{
    NetworkBufferDescriptor_t ** ppDcpt = ( NetworkBufferDescriptor_t ** ) (&pPkt->pDSeg->segClientData32);
    configASSERT( ( ( uint32_t ) ppDcpt & ( sizeof( uint32_t ) - 1 ) ) == 0 );
    *ppDcpt = pxDcpt;
}

uint8_t * PIC32_NetworkBufferAllocate( size_t reqLength, NetworkBufferDescriptor_t * pxDcpt )
{
    TCPIP_MAC_PACKET* pNewPkt;
    uint8_t* pBuffer = PIC32_PktAlloc( sizeof( TCPIP_MAC_PACKET ), reqLength - sizeof( TCPIP_MAC_ETHERNET_HEADER ), PIC32_MacPacketAcknowledge, &pNewPkt );
    if(pxDcpt != NULL && pBuffer != NULL)
    {
#if (PIC32_DEBUG_PADDING_OFFSET != 0)
        // check that the ipBUFFER_PADDING is calculated correctly! 
        uint8_t* pSegLoad = pNewPkt->pDSeg->segLoad;
        uint8_t* pCliData = pNewPkt->pDSeg->segClientData;
        uint32_t dcptOffs = pSegLoad - pCliData;
        configASSERT(dcptOffs == ipBUFFER_PADDING);
#endif  // (PIC32_DEBUG_PADDING_OFFSET != 0)
        // store the network dcpt in the packet segment!
        PIC32_SetPktNetDescriptor(pNewPkt, pxDcpt);
        DbgTrace_NetBufferAlloc(pBuffer, pxDcpt, pNewPkt);
    }

    return pBuffer;
}

// stores the network descriptor in the Ethernet buffer
// Note: this is done w/o knowledge of the MAC packet or segment!
// Note: the NetworkBufferDescriptor_t pointer is currently stored in pMacPkt->pDSeg->segClientData32
// However, FreeRTOS does not know/use the Harmony MAC_PACKET structure, but ipBUFFER_PADDING instead.
// So, the ipBUFFER_PADDING has to match the offset of the segClientData32 (see PIC32_DEBUG_PADDING_OFFSET above).
// This offset starts from the pDSeg->segLoad (unaligned) and is calculated as the sum of the following:
//      8   - cache line alignment so that segBuffer is cache aligned
//              This is done by the H3 packet allocator
//      2   - this is the offset of segLoad vs segBuffer (MAC_ETH header is 14 bytes, so it will start on an M2 != M4 address)
//      8   - size of the TCPIP_MAC_SEGMENT_GAP_DCPT
//      4   - size of the segClientData32 field
void PIC32_SetBuffNetDescriptor(NetworkBufferDescriptor_t* pxDcpt)
{
    NetworkBufferDescriptor_t ** ppDcpt = ( NetworkBufferDescriptor_t ** ) ( pxDcpt->pucEthernetBuffer - ipBUFFER_PADDING );
    configASSERT( ( ( uint32_t ) ppDcpt & ( sizeof( uint32_t ) - 1 ) ) == 0 );
    *ppDcpt = pxDcpt;
}

/* deallocates a network buffer previously allocated */
/* with PIC32_NetworkBufferAllocate */
void PIC32_NetworkBufferFree( uint8_t * pNetworkBuffer )
{
    if( pNetworkBuffer != 0 )
    {
        // restore the TCPIP_MAC_PACKET from the packet buffer 
        uint8_t* segLoad = pNetworkBuffer;
        uint8_t* segBuffer = (uint8_t*)((uint32_t)segLoad & macOffsetMask);
        TCPIP_MAC_SEGMENT_GAP_DCPT* pGap = (TCPIP_MAC_SEGMENT_GAP_DCPT*)(segBuffer + gapDcptOffset);
        configASSERT( ( ( uint32_t ) pGap & ( sizeof( uint32_t ) - 1 ) ) == 0 );
        TCPIP_MAC_PACKET* pPkt = pGap->segmentPktPtr;

        configASSERT( ( pPkt != 0 ) );

        if( pPkt->ackFunc != 0 )
        {
            ( *pPkt->ackFunc )( pPkt, pPkt->ackParam );
        }
        else
        { /* ??? */
            PIC32_MacPacketOrphan( pPkt );
        }
    }
}

/* associates the current MAC packet with a network descriptor */
/* mainly for RX packet */
static void PIC32_MacAssociate( TCPIP_MAC_PACKET * pRxPkt, NetworkBufferDescriptor_t * pxBufferDescriptor, size_t pktLength )
{
    uint8_t * pPktBuff = pRxPkt->pDSeg->segLoad; 
    pxBufferDescriptor->pucEthernetBuffer = pPktBuff;
    pxBufferDescriptor->xDataLength = pktLength;
    pxBufferDescriptor->pxInterface = xMacNetInterface;
    pxBufferDescriptor->pxEndPoint = FreeRTOS_FirstEndPoint(xMacNetInterface);  // @@@@_aa: TODO make sure this is correct! Are there multiple endpoints?
    

    /* make sure this is a properly allocated packet */
    uint8_t* segBuffer = pRxPkt->pDSeg->segBuffer; 
    TCPIP_MAC_SEGMENT_GAP_DCPT* pGap = (TCPIP_MAC_SEGMENT_GAP_DCPT*)(segBuffer + gapDcptOffset);
    TCPIP_MAC_PACKET* pMacPkt = pGap->segmentPktPtr;
    configASSERT( ( ( uint32_t ) pMacPkt & ( sizeof( uint32_t ) - 1 ) ) == 0 );

    if( pMacPkt != pRxPkt )
    {
        configASSERT( false );
    }

    // store the network dcpt in the packet segment!
    PIC32_SetPktNetDescriptor(pRxPkt, pxBufferDescriptor);
}

static void PIC32_MacPacketOrphan( TCPIP_MAC_PACKET * pPkt )
{
    TCPIP_PKT_PacketFree( pPkt );
    configASSERT( false );
}

#if ( PIC32_MAC_DEBUG_COMMANDS != 0 )
static TCPIP_MAC_STATISTICS_REG_ENTRY regEntries[ 50 ];
static void PIC32_Command_MacInfo( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv )
{
    TCPIP_MAC_RES macRes;
    TCPIP_MAC_RX_STATISTICS rxStatistics;
    TCPIP_MAC_TX_STATISTICS txStatistics;
    TCPIP_MAC_STATISTICS_REG_ENTRY * pRegEntry;
    size_t jx, hwEntries;
    char entryName[ sizeof( pRegEntry->registerName ) + 1 ];

    const void * cmdIoParam = pCmdIO->cmdIoParam;

    if( argc != 1 )
    {
        ( *pCmdIO->pCmdApi->msg )( cmdIoParam, "Usage: macinfo \r\n" );
        ( *pCmdIO->pCmdApi->msg )( cmdIoParam, "Ex: macinfo \r\n" );

        return;
    }

    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "Interface: %s driver statistics\r\n", macObject->macName );
    macRes = ( macObject->MAC_StatisticsGet )( macCliHandle, &rxStatistics, &txStatistics );

    if( macRes == TCPIP_MAC_RES_OK )
    {
        ( *pCmdIO->pCmdApi->print )( cmdIoParam, "\tnRxOkPackets: %d, nRxPendBuffers: %d, nRxSchedBuffers: %d, ",
                rxStatistics.nRxOkPackets, rxStatistics.nRxPendBuffers, rxStatistics.nRxSchedBuffers );
        ( *pCmdIO->pCmdApi->print )( cmdIoParam, "nRxErrorPackets: %d, nRxFragmentErrors: %d\r\n", rxStatistics.nRxErrorPackets, rxStatistics.nRxFragmentErrors );
        ( *pCmdIO->pCmdApi->print )( cmdIoParam, "\tnTxOkPackets: %d, nTxPendBuffers: %d, nTxErrorPackets: %d, nTxQueueFull: %d\r\n",
                txStatistics.nTxOkPackets, txStatistics.nTxPendBuffers, txStatistics.nTxErrorPackets, txStatistics.nTxQueueFull );
    }
    else
    {
        ( *pCmdIO->pCmdApi->msg )( cmdIoParam, "\tnot supported\r\n" );
    }

    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "Interface: %s hardware statistics\r\n", macObject->macName );
    macRes = ( macObject->MAC_RegisterStatisticsGet )( macCliHandle, regEntries, sizeof( regEntries ) / sizeof( *regEntries ), &hwEntries );

    if( macRes == TCPIP_MAC_RES_OK )
    {
        entryName[ sizeof( entryName ) - 1 ] = 0;

        for( jx = 0, pRegEntry = regEntries; jx < hwEntries && jx < sizeof( regEntries ) / sizeof( *regEntries ); jx++, pRegEntry++ )
        {
            strncpy( entryName, pRegEntry->registerName, sizeof( entryName ) - 1 );
            ( *pCmdIO->pCmdApi->print )( cmdIoParam, "\t%s: 0x%8x\r\n", entryName, pRegEntry->registerValue );
        }
    }
    else
    {
        ( *pCmdIO->pCmdApi->msg )( cmdIoParam, "\tnot supported\r\n" );
    }

}

static void PIC32_Command_NetInfo( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv )
{
    const void * cmdIoParam = pCmdIO->cmdIoParam;

    union
    {
        uint32_t ul;
        uint8_t b[ 4 ];
    }
    sUl;

    sUl.ul = FreeRTOS_GetIPAddress();

    bool linkUp = FreeRTOS_IsNetworkUp() == pdTRUE;

    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "IP address: %d.%d.%d.%d\r\n", sUl.b[ 0 ], sUl.b[ 1 ], sUl.b[ 2 ], sUl.b[ 3 ] );
    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "Link is: %s\r\n", linkUp ? "Up" : "Down" );

}

static void PIC32_Command_Discard( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv )
{   // rxdiscard <0/1>

    const void * cmdIoParam = pCmdIO->cmdIoParam;
    if(argc > 1)
    {
        pic32ForceRxDiscard = strtol(argv[1], NULL, 10);
    }

    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "rxdiscard is: %d\r\n", pic32ForceRxDiscard);

}


#if (PIC32_MAC_RX_STATS != 0)
static void PIC32_Command_Stat( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv )
{
    const void * cmdIoParam = pCmdIO->cmdIoParam;

    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "rxPktOk: %d, rxPktNoBuffer: %d, rxPktEventFail: %d\r\n", rxPktOk, rxPktNoBuffer, rxPktEventFail);
    ( *pCmdIO->pCmdApi->print )( cmdIoParam, "rxPktNotConsider: %d, rxPktOrphan: %d, rxPktDiscard: %d, rxPktMultiSeg: %d\r\n", rxPktNotConsider, rxPktOrphan, rxPktDiscard, rxPktMultiSeg);

}

#endif  // (PIC32_MAC_RX_STATS != 0)



#endif /* (PIC32_MAC_DEBUG_COMMANDS != 0) */


#if (PIC32_NET_ALLOC_TRACE != 0)
// tracing/debugging for FreeRTOS allocated buffers
typedef struct
{
    uint8_t*                pBuff;      // returned allocated buffer
    TCPIP_MAC_PACKET*       pPkt;       // packet it belongs to
    TCPIP_MAC_DATA_SEGMENT* pDSeg; // corresponding segment
    uint8_t*                segLoad;    // segLoad pointer
    uint8_t*                segBuffer;  // segBuffer pointer
    NetworkBufferDescriptor_t* pxDcpt; // corresponding Net dcpt
    uint32_t                segClientData32;    // value stored in the clientData
    uint32_t*               segCliAdd;      // address of the client data
}PIC32_TRACE_NET_ALLOC;


PIC32_TRACE_NET_ALLOC netAllocTrace[16] = { 0 };  // adjust size as needed
uint32_t netTraceIx = 0;
uint32_t netTraceCnt = 0;
static void DbgTrace_NetBufferAlloc(uint8_t* pBuffer, NetworkBufferDescriptor_t* pxDcpt, TCPIP_MAC_PACKET* pNewPkt)
{
    PIC32_TRACE_NET_ALLOC* pTrace = netAllocTrace + netTraceIx;
    pTrace->pBuff = pBuffer;
    pTrace->pPkt = pNewPkt;
    pTrace->pDSeg = pNewPkt->pDSeg;
    pTrace->segLoad = pNewPkt->pDSeg->segLoad;
    pTrace->segBuffer = pNewPkt->pDSeg->segBuffer;
    pTrace->pxDcpt = pxDcpt;
    pTrace->segClientData32 = pNewPkt->pDSeg->segClientData32;
    pTrace->segCliAdd = &pNewPkt->pDSeg->segClientData32;
    netTraceCnt++;
    if(++netTraceIx == sizeof(netAllocTrace) / sizeof(*netAllocTrace))
    {
        netTraceIx = 0;
    }
}

       
#endif // (PIC32_NET_ALLOC_TRACE != 0)

#if (PIC32_TASK_CREATE_TRACE != 0)
typedef struct
{
    char    printBuff[100];
}PIC32_TASK_TRACE;
PIC32_TASK_TRACE pic32TaskTrace[16];

uint32_t pic32TaskTraceIx = 0;
uint32_t pic32TaskTraceCnt = 0;
PIC32_TASK_TRACE* pic32FirstTrace = 0;
PIC32_TASK_TRACE* pic32LastTrace = 0;

void aaPrintTask(const char* const pcName, const configSTACK_DEPTH_TYPE uxStackDepth, UBaseType_t uxPriority, TaskHandle_t taskH)
{
    if(pic32FirstTrace == 0)
    {
        pic32FirstTrace = pic32TaskTrace + 0;
    }

    pic32LastTrace = pic32TaskTrace + pic32TaskTraceIx;
    sprintf(pic32LastTrace->printBuff, "task - name: %s, stack: %d, pri: %d, handle: %p", pcName, uxStackDepth, (uint16_t)uxPriority, taskH);
    if(++pic32TaskTraceIx == sizeof(pic32TaskTrace) / sizeof(*pic32TaskTrace))
    {
        pic32TaskTraceIx = 0;
    }
    pic32TaskTraceCnt++;

}
#endif  // (PIC32_TASK_CREATE_TRACE != 0)

// @@@@_aa: TODO aa: add PIC32_FLASH_PKCS_COMMANDS?
//
