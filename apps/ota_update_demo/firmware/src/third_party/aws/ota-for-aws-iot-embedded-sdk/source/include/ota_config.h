/*
 * AWS IoT Over-the-air Update v3.4.0
 * Copyright (C) 2020 Amazon.com, Inc. or its affiliates.  All Rights Reserved.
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
 */
 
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

/**
 * @file ota_config.h
 * @brief This represents the custom values for the configuration macros
 * for the OTA library.
 */

#ifndef OTA_CONFIG_H
#define OTA_CONFIG_H


/************ Logging configuration for the Demo ************/
#include "logging_levels.h"

/* Logging configuration for the Demo. */
#ifndef LIBRARY_LOG_NAME
    #define LIBRARY_LOG_NAME    "OTA Library"
#endif

#ifndef LIBRARY_LOG_LEVEL
    #define LIBRARY_LOG_LEVEL    LOG_INFO
#endif

#include "logging_stack.h"
/************ End of logging configuration ************/

/**
 * @brief Log base 2 of the size of the file data block message (excluding the
 * header).
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '12'
 */
#define otaconfigLOG2_FILE_BLOCK_SIZE    12UL

/**
 * @brief number of blocks to statically track in an OTA.
 *
 * <b>Possible values:</b> Any unsigned integer. <br>
 * <b>Default value:</b> '128'
 */
#define otaconfigMAX_BLOCK_BITMAP_SIZE    128U

/**
 * @brief Milliseconds to wait for the self test phase to succeed before we
 * force reset.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '16000'
 */
#define otaconfigSELF_TEST_RESPONSE_WAIT_MS    16000U

/**
 * @brief Milliseconds to wait before requesting data blocks from the OTA
 * service if nothing is happening.
 *
 * @note The wait timer is reset whenever a data block is received from the OTA
 * service so we will only send the request message after being idle for this
 * amount of time.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '10000'
 */
#define otaconfigFILE_REQUEST_WAIT_MS    10000U

/**
 * @brief The maximum allowed length of the thing name used by the OTA agent.
 *
 * @note AWS IoT requires Thing names to be unique for each device that
 * connects to the broker. Likewise, the OTA agent requires the developer to
 * construct and pass in the Thing name when initializing the OTA agent. The
 * agent uses this size to allocate static storage for the Thing name used in
 * all OTA base topics. Namely $aws/things/thingName
 *
 * AWS IoT Core limits the ThingName length to 128 characters maximum. For more,
 * see the AWS IoT Core Quotas here -
 * https://console.aws.amazon.com/servicequotas/home/services/iotcore/quotas/L-83BC2FA9
 *
 * <b>Possible values:</b> Any unsigned 32 integer - though practical limit is 128 <br>
 * <b>Default value:</b> '128'
 */
#define otaconfigMAX_THINGNAME_LEN    128U

/**
 * @brief The maximum number of data blocks requested from OTA streaming
 * service.
 *
 * @note This configuration parameter is sent with data requests and represents
 * the maximum number of data blocks the service will send in response. The
 * maximum limit for this must be calculated from the maximum data response
 * limit (128 KB from service) divided by the block size. For example if block
 * size is set as 1 KB then the maximum number of data blocks that we can
 * request is 128/1 = 128 blocks. Configure this parameter to this maximum
 * limit or lower based on how many data blocks response is expected for each
 * data requests.
 *
 * <b>Possible values:</b> Any unsigned 32 integer value greater than 0. <br>
 * <b>Default value:</b> '1'
 */
#define otaconfigMAX_NUM_BLOCKS_REQUEST    1U

/**
 * @brief The maximum number of requests allowed to send without a response
 * before we abort.
 *
 * @note This configuration parameter sets the maximum number of times the
 * requests are made over the selected communication channel before aborting
 * and returning error.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '32'
 */
#define otaconfigMAX_NUM_REQUEST_MOMENTUM    32U

/**
 * @brief How frequently the device will report its OTA progress to the cloud.
 *
 * @note Device will update the job status with the number of blocks it has received every certain
 * number of blocks it receives. For example, 64 means device will update job status every 64 blocks
 * it receives.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '64'
 */
#define otaconfigOTA_UPDATE_STATUS_FREQUENCY    64U

/**
 * @brief The number of data buffers reserved by the OTA agent.
 *
 * @note This configurations parameter sets the maximum number of static data
 * buffers used by the OTA agent for job and file data blocks received.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '1'
 */
#define otaconfigMAX_NUM_OTA_DATA_BUFFERS    3U

/**
 * @brief Flag to enable booting into updates that have an identical or lower
 * version than the current version.
 *
 * @note Set this configuration parameter to '1' to disable version checks.
 * This allows updates to an identical or lower version. This is provided for
 * testing purpose and it's recommended to always update to higher version and
 * keep this configuration disabled.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '0'
 */
#define otaconfigAllowDowngrade    0U

/**
 * @brief The file type id received in the job document.
 *
 * @note The file type id received in the job document that allows devices
 * to identify the type of file received from the cloud. This configuration
 * defines the file type id used for firmware updates. If this is changed
 * then the updated value must be used while creating firmware update jobs.
 *
 */
#define configOTA_FIRMWARE_UPDATE_FILE_TYPE_ID    0U

/**
 * @brief The polling timeout (milliseconds) to receive messages from event queue.
 *
 * <b>Possible values:</b> Any unsigned 32 integer. <br>
 * <b>Default value:</b> '1000'
 */
#define configOTA_POLLING_EVENTS_TIMEOUT_MS    ( 1000U )

/**
 * @brief Whether to use const qualifier for the appFirmwareVersion variable.
 *
 * @note In some cases the appFirmwareVersion variable cannot be declared as const
 * because the version is read out during runtime.
 *
 * <b>Possible values:</b><br>
 * appFirmwareVersion is const - ( 0 ) <br>
 * appFirmwareVersion is non-const - ( 1 ) <br>
 * <b>Default value:</b>  '0'
 */
#define OTA_USE_NONCONST_APPVERSION    ( 0U )


#endif /* ifndef OTA_CONFIG_H */
