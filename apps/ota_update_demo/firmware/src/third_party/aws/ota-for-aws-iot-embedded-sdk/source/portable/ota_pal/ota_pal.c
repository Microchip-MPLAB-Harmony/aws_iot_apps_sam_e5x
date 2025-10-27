/*
 * Amazon FreeRTOS OTA PAL for Curiosity PIC32MZEF V1.0.4
 * Copyright (C) 2018 Amazon.com, Inc. or its affiliates.  All Rights Reserved.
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


/*lint -e9045 Ignore advisories about non-hidden definitions in header files. */
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "iot_pkcs11.h"
#include "ota_nvm.h"
#include "peripheral/nvmctrl/plib_nvmctrl.h"
#include "peripheral/wdt/plib_wdt.h"
#include "ota_appversion32.h"
#include "ota_platform_interface.h"
#include "ota_private.h"
#include "ota_pal.h"
#include "ota.h"
#include "aws_ota_codesigner_certificate.h"
#include "code_signature_verification.h"

extern const AppVersion32_t appFirmwareVersion;

#define AWS_BOOT_LOADER_SIZE  0x4000
#define AWS_NVM_QUAD_SIZE    16 
#define AWS_BOOT_IMAGE_DESCR_SIZE AWS_NVM_BLOCK_SIZE // 1 Block

#define DEFINE_OTA_METHOD_NAME( name )    static const char OTA_METHOD_NAME[] = name;
#define OTA_LOG_L1         SYS_CONSOLE_PRINT

/* Specify the OTA signature algorithm we support on this platform. */
const char OTA_JsonFileSignatureKey[ OTA_FILE_SIG_KEY_STR_MAX_LENGTH ] = "sig-sha256-ecdsa";

#define OTA_HALF_SECOND_DELAY            pdMS_TO_TICKS( 500UL )

/* definitions shared with the resident bootloader. */
#define AWS_BOOT_IMAGE_SIGNATURE         "@AFRTOS"
#define AWS_BOOT_IMAGE_SIGNATURE_SIZE    ( 7U )

/* Microchip PAL error codes. */

#define MCHP_ERR_NONE                       0     /* No error. */
#define MCHP_ERR_INVALID_CONTEXT            -1    /* The context valiation failed. */
#define MCHP_ERR_ADDR_OUT_OF_RANGE          -2    /* The block write address was out of range. */
#define MCHP_ERR_FLASH_WRITE_FAIL           -3    /* We failed to write data to flash. */
#define MCHP_ERR_FLASH_ERASE_FAIL           -4    /* The flash erase operation failed. */
#define MCHP_ERR_NOT_PENDING_COMMIT         -5    /* Image isn't in the Pending Commit state. */

#define AWS_BOOT_FLAG_IMG_NEW               0xffU /* 11111111b A new image that hasn't yet been run. */
#define AWS_BOOT_FLAG_IMG_PENDING_COMMIT    0xfeU /* 11111110b Image is pending commit and is ready for self test. */
#define AWS_BOOT_FLAG_IMG_VALID             0xfcU /* 11111100b The image was accepted as valid by the self test code. */
#define AWS_BOOT_FLAG_IMG_INVALID           0xf8U /* 11111000b The image was NOT accepted by the self test code. */

/*
 * Image Header.
 */
typedef union
{
    uint32_t ulAlign[ 4 ]; /* Force image header to be 16 bytes. */
    struct
    {
        char cImgSignature[ AWS_BOOT_IMAGE_SIGNATURE_SIZE ]; /* Signature identifying a valid application: AWS_BOOT_IMAGE_SIGNATURE. */
        uint8_t ucImgFlags;                                  /* Flags from the AWS_BOOT_IMAGE_FLAG_IMG*, above. */
        uint32_t ulReserved[2];
    };                                                       /*lint !e657 This non-portable structure is strictly for the Microchip platform. */
} BootImageHeader_t;


/*
 * Image Trailer.
 */
typedef struct
{
    uint8_t aucSignatureType[ OTA_FILE_SIG_KEY_STR_MAX_LENGTH ]; /* Signature Type. */
    uint32_t ulSignatureSize;                                    /* Signature size. */
    uint8_t aucSignature[ kOTA_MaxSignatureSize ];               /* Signature */
    uint32_t ulSize;                                             /* Size of Image */
    uint32_t ulReserved[2];                                    /* Signature size. */
} BootImageTrailer_t;


/* Boot application image descriptor.
 * Total size is 32 bytes (NVM programming does 16 bytes at a time)
 * This is the descriptor used by the bootloader
 * to maintain the application images.
 */
typedef struct
{
    BootImageHeader_t xImgHeader; /* Application image header (8 bytes). */
    uint32_t ulSequenceNum;       /* OTA sequence number. Higher is newer. */
    /* Use byte pointers for image addresses so pointer math doesn't use incorrect scalars. */
    const uint8_t * pvStartAddr;  /* Image start address. */
    const uint8_t * pvEndAddr;    /* Image end address. */
    const uint8_t * pvExecAddr;   /* Execution start address. */
    BootImageTrailer_t xImageTrailer; /* Image Trailer address */
} BootImageDescriptor_t;

/**
 * Regarding MISRA 2012 requirements and the following values, first, the values
 * are based on definitions in an external SDK. For maintenance and portability,
 * it is undesirable to modify the external header files or duplicate their
 * contents. Second, the values in question are, by definition of the framework,
 * valid virtual addresses that are allocated for firmware image storage.
 */

/* The current running image is always in the lower flash bank. */
static const uint8_t * pcFlashLowerBankStart = ( uint8_t * ) NVMCTRL_FLASH_START_ADDRESS + AWS_BOOT_LOADER_SIZE; /*lint !e9048 !e9078 !e923 Please see comment header block above. */

/* The new image is always programmed in the upper flash bank. */
static const uint8_t * pcProgImageBankStart = ( uint8_t * ) ( ( uint32_t ) NVMCTRL_FLASH_START_ADDRESS + ( ( uint32_t ) NVMCTRL_FLASH_SIZE / 2UL ) ) + AWS_BOOT_LOADER_SIZE; /*lint !e9048 !e9078 !e923 Please see comment header block above. */
static const uint32_t ulFlashImageMaxSize = ( uint32_t ) ( ( ( uint32_t ) NVMCTRL_FLASH_SIZE / 2UL )) - AWS_BOOT_LOADER_SIZE - AWS_BOOT_IMAGE_DESCR_SIZE;

typedef struct
{
    const OtaFileContext_t * pxCurOTAFile; /* Current OTA file to be processed. */
    uint32_t ulLowImageOffset;              /* Lowest offset/address in the application image. */
    uint32_t ulHighImageOffset;             /* Highest offset/address in the application image. */
} OTA_OperationDescriptor_t;

/* NOTE that this implementation supports only one OTA at a time since it uses a single static instance. */
static OTA_OperationDescriptor_t xCurOTAOpDesc;         /* current OTA operation in progress. */
static OTA_OperationDescriptor_t * pxCurOTADesc = NULL; /* pointer to current OTA operation. */

static OtaPalStatus_t otaPal_CheckFileSignature( OtaFileContext_t * const C );
static uint8_t * otaPal_ReadAndAssumeCertificate( const uint8_t * const pucCertName,
                                                  uint32_t * const ulSignerCertSize );
static CK_RV prvGetCertificateHandle( CK_FUNCTION_LIST_PTR pxFunctionList,
                                      CK_SESSION_HANDLE xSession,
                                      const char * pcLabelName,
                                      CK_OBJECT_HANDLE_PTR pxCertHandle );
static CK_RV prvGetCertificate( const char * pcLabelName,
                                uint8_t ** ppucData,
                                uint32_t * pulDataSize );

static __inline__ bool prvContextValidate( OtaFileContext_t * C )
{  
    return( ( pxCurOTADesc != NULL ) && ( C != NULL ) &&
            ( pxCurOTADesc->pxCurOTAFile == C ) &&
            ( C->pFile == ( uint8_t * ) pxCurOTADesc ) ); /*lint !e9034 This preserves the abstraction layer. */          
}

static __inline__ void prvContextClose( OtaFileContext_t * C )
{
    if( NULL != C )
    {
        C->pFile = NULL;
    }

    xCurOTAOpDesc.pxCurOTAFile = NULL;
    pxCurOTADesc = NULL;
}

static bool prvContextUpdateImageHeaderAndTrailer( OtaFileContext_t * C )
{
    DEFINE_OTA_METHOD_NAME( "prvContextUpdateImageHeaderAndTrailer" );

    BootImageDescriptor_t xImgDesc;
    BootImageDescriptor_t * pxImgDesc;
    BootImageDescriptor_t *pxOldImgDesc;
    bool bProgResult=false;

    /**
     * Regarding MISRA 2012 requirements and this function, the implementation
     * of the PAL is such that there are two OTA flash banks and each starts with
     * a descriptor structure.
     *
     * Virtual address translation is a requirement of the platform and the
     * translation macros are in the Microchip SDK. They require bitwise address
     * manipulation.
     */

    /* Pointer to the app descriptor in the flash upper page. */
    pxImgDesc = ( BootImageDescriptor_t * ) (( pcProgImageBankStart ) + ulFlashImageMaxSize); 
    pxOldImgDesc = (BootImageDescriptor_t *) ((pcFlashLowerBankStart) + ulFlashImageMaxSize); 

    if(pxOldImgDesc->ulSequenceNum != appFirmwareVersion.u.unsignedVersion32)
    {
        memcpy(&xImgDesc, pxOldImgDesc, sizeof(xImgDesc));    
        xImgDesc.ulSequenceNum = appFirmwareVersion.u.unsignedVersion32;
        bProgResult = (bool) AWS_NVM_WriteDescriptor((uint8_t *)pxOldImgDesc,
           (uint8_t *) &xImgDesc,
           sizeof (xImgDesc));
        OTA_LOG_L1("[%s] OTA Sequence Number #1: %d 0x%x\r\n", OTA_METHOD_NAME, bProgResult, pxOldImgDesc->ulSequenceNum);
    }
    
    /* If header write is successful write trailer. */
    memcpy(&xImgDesc, pxImgDesc, sizeof(xImgDesc));
    
    memcpy(xImgDesc.xImgHeader.cImgSignature,
        AWS_BOOT_IMAGE_SIGNATURE,
        sizeof ( xImgDesc.xImgHeader.cImgSignature));
    xImgDesc.xImgHeader.ucImgFlags = AWS_BOOT_FLAG_IMG_NEW;
    xImgDesc.ulSequenceNum = appFirmwareVersion.u.unsignedVersion32 + 1;

    /* Create image trailer. */
    memcpy( xImgDesc.xImageTrailer.aucSignatureType, OTA_JsonFileSignatureKey, sizeof( OTA_JsonFileSignatureKey ) );
    xImgDesc.xImageTrailer.ulSignatureSize = C->pSignature->size;
    memcpy( xImgDesc.xImageTrailer.aucSignature, C->pSignature->data, C->pSignature->size );
    xImgDesc.xImageTrailer.ulSize = C->fileSize;

    /* Write header to flash. */
    bProgResult = ( bool ) AWS_NVM_WriteDescriptor( ( uint8_t * )pxImgDesc,
                                                           ( uint8_t * ) &xImgDesc,
                                                           sizeof( xImgDesc ) );
    
    OTA_LOG_L1("[%s] OTA Sequence Number: 0x%x %d\r\n", OTA_METHOD_NAME, bProgResult, pxImgDesc->ulSequenceNum);
    
    OTA_LOG_L1( "[%s] Writing Trailer at: 0x%08x\n", OTA_METHOD_NAME, pxImgDesc );

    return bProgResult;
}

/*
 * Turns the watchdog timer off.
 */
static void prvPAL_WatchdogDisable(void) {
    DEFINE_OTA_METHOD_NAME( "prvPAL_WatchdogDisable" );

    OTA_LOG_L1( "[%s] Disable watchdog timer. \n", OTA_METHOD_NAME );
	WDT_Disable();
    /* Turn off the WDT. */
    // Application dependent, so left blank now
}


/**
 * @brief Attempts to create a new receive file to write the file chunks to as
 * they come in.
 */
OtaPalStatus_t otaPal_CreateFileForRx(OtaFileContext_t * C) {
    DEFINE_OTA_METHOD_NAME( "otaPal_CreateFileForRx" );

    int32_t lErr = MCHP_ERR_NONE;
    OtaPalStatus_t xReturnCode = kOTA_Err_Uninitialized;
    BootImageDescriptor_t  * pcFlashLowerBankStartx = ( BootImageDescriptor_t * ) (pcFlashLowerBankStart + ulFlashImageMaxSize);
    BootImageDescriptor_t  * pcProgImageBankStartx = ( BootImageDescriptor_t * ) (pcProgImageBankStart +ulFlashImageMaxSize);
	/*Disable the watchdog timer. */
    prvPAL_WatchdogDisable();

    /* Check parameters. The filepath is unused on this platform so ignore it. */
    if (NULL == C) {
        OTA_LOG_L1( "[%s] Error: context pointer is null.\r\n", OTA_METHOD_NAME );
        lErr = MCHP_ERR_INVALID_CONTEXT;
    } else {
        /* Program this new file in the upper flash bank. */
        if (AWS_FlashEraseUpdateBank() == (bool) pdFALSE) {
            OTA_LOG_L1( "[%s] Error: Failed to erase the flash!\r\n", OTA_METHOD_NAME );
            lErr = MCHP_ERR_FLASH_ERASE_FAIL;
        } else {
            pxCurOTADesc = &xCurOTAOpDesc;
            pxCurOTADesc->pxCurOTAFile = C;
            pxCurOTADesc->ulLowImageOffset = 0;
            pxCurOTADesc->ulHighImageOffset = 0;

            OTA_LOG_L1( "[%s] Receive file created [0x%x] [0x%x].\r\n", OTA_METHOD_NAME,pcFlashLowerBankStartx,pcProgImageBankStartx );
            C->pFile = ( uint8_t * ) pxCurOTADesc;
        }
    }

    if (MCHP_ERR_NONE == lErr) {
        xReturnCode = kOTA_Err_None;
    } else {
        xReturnCode = ( uint32_t ) kOTA_Err_RxFileCreateFailed | ( ( ( uint32_t ) lErr ) & ( uint32_t ) kOTA_PAL_ErrMask ); /*lint !e571 intentionally cast lErr to larger composite error code. */
    }

    return xReturnCode;
}

/**
 * @brief Aborts access to an existing open file. This is only valid after a job
 * starts successfully.
 */
OtaPalStatus_t otaPal_Abort(OtaFileContext_t * C) {
    DEFINE_OTA_METHOD_NAME( "otaPal_Abort" );
    BootImageDescriptor_t  * pcFlashLowerBankStartx = ( BootImageDescriptor_t * ) (pcFlashLowerBankStart +  ulFlashImageMaxSize);
    BootImageDescriptor_t  * pcProgImageBankStartx = ( BootImageDescriptor_t * ) (pcProgImageBankStart + ulFlashImageMaxSize);


    /* Check for null file handle since we may call this before a file is actually opened. */
    prvContextClose( C );
    OTA_LOG_L1( "[%s] Abort - OK [0x%x] [0x%x] \r\n", OTA_METHOD_NAME, (uint32_t)pcFlashLowerBankStartx,  (uint32_t)pcProgImageBankStartx);

    return kOTA_Err_None;
}

/* Write a block of data to the specified file.
 * Returns the number of bytes written on success or negative error code.
 */
int16_t otaPal_WriteBlock( OtaFileContext_t * const C,
                           uint32_t ulOffset,
                           uint8_t * const pcData,
                           uint32_t ulBlockSize) 
{
    int16_t sReturnVal = 0;
    uint8_t * pucWriteData = pcData;
    uint32_t ulWriteBlockSzie = ulBlockSize;

    if (prvContextValidate(C) == (bool) pdFALSE) {
        sReturnVal = MCHP_ERR_INVALID_CONTEXT;
    } else if ((ulOffset + ulBlockSize) > ulFlashImageMaxSize) { /* invalid address. */
        sReturnVal = MCHP_ERR_ADDR_OUT_OF_RANGE;
    } else /* Update the image offsets. */ {
        if (ulOffset < pxCurOTADesc->ulLowImageOffset) {
            pxCurOTADesc->ulLowImageOffset = ulOffset;
        }

        if ((ulOffset + ulBlockSize) > pxCurOTADesc->ulHighImageOffset) {
            pxCurOTADesc->ulHighImageOffset = ulOffset + ulBlockSize;
        }

        const uint8_t * pucFlashAddr = &pcProgImageBankStart[ ulOffset ]; /* Image descriptor is not part of the image. */
        if (AWS_FlashProgramBlock(pucFlashAddr, pucWriteData, ulWriteBlockSzie) == (bool) pdFALSE) { /* Failed to program block to flash. */
            sReturnVal = MCHP_ERR_FLASH_WRITE_FAIL;
        } else { /* Success. */
            sReturnVal = ( int16_t ) ulBlockSize;
        }
        
    }

    return sReturnVal;
}

/**
 * @brief Closes the specified file. This will also authenticate the file if it
 * is marked as secure.
 */
OtaPalStatus_t otaPal_CloseFile(OtaFileContext_t * C) {
    DEFINE_OTA_METHOD_NAME( "otaPal_CloseFile" );

    OtaPalStatus_t eResult = kOTA_Err_None;

    if (prvContextValidate(C) == (bool) pdFALSE) {
        eResult = kOTA_Err_FileClose;
    }

    if (kOTA_Err_None == eResult) {
        /* Verify that a block has actually been written by checking that the high image offset
         *  is greater than the low image offset. If that is not the case, then an invalid memory location
         *  may get passed to CRYPTO_SignatureVerificationUpdate, resulting in a data bus error. */
        if( ( C->pSignature != NULL ) &&
                (pxCurOTADesc->ulHighImageOffset > pxCurOTADesc->ulLowImageOffset)) {
            OTA_LOG_L1( "[%s] Authenticating and closing file.\r\n", OTA_METHOD_NAME );

            /* Verify the file signature, close the file and return the signature verification result. */
            eResult = otaPal_CheckFileSignature( C );
        } else {
            eResult = kOTA_Err_SignatureCheckFailed;
        }
    }

    if (kOTA_Err_None == eResult) {
        /* Update the image header. */
        OTA_LOG_L1( "[%s] %s signature verification passed.\r\n", OTA_METHOD_NAME, OTA_JsonFileSignatureKey );

        if (prvContextUpdateImageHeaderAndTrailer(C) == (bool) pdTRUE) {
            OTA_LOG_L1( "[%s] Image header updated.\r\n", OTA_METHOD_NAME );
        } else {
            OTA_LOG_L1( "[%s] ERROR: Failed to update the image header.\r\n", OTA_METHOD_NAME );
            eResult = kOTA_Err_FileClose;
        }
    } else {
        OTA_LOG_L1( "[%s] ERROR: Failed to pass %s signature verification: %d.\r\n", OTA_METHOD_NAME,
                    OTA_JsonFileSignatureKey, eResult );
    }

    prvContextClose( C );
    return eResult;
}

static OtaPalStatus_t otaPal_CheckFileSignature(OtaFileContext_t * const C) {
 
    DEFINE_OTA_METHOD_NAME( "otaPal_CheckFileSignature" );
    
    OtaPalStatus_t eResult;
    uint32_t ulSignerCertSize;
    void * pvSigVerifyContext;
    uint8_t * pucSignerCert = NULL;

    /* Verify an ECDSA-SHA256 signature. */
    if( CRYPTO_SignatureVerificationStart( &pvSigVerifyContext, cryptoASYMMETRIC_ALGORITHM_ECDSA,
            cryptoHASH_ALGORITHM_SHA256) == pdFALSE) {
        eResult = kOTA_Err_SignatureCheckFailed;
    } else {
        OTA_LOG_L1( "[%s] Started %s signature verification, file: %s\r\n", OTA_METHOD_NAME,
                    OTA_JsonFileSignatureKey, ( const char * ) C->pCertFilepath );
        pucSignerCert = otaPal_ReadAndAssumeCertificate( ( const uint8_t * const ) C->pCertFilepath, &ulSignerCertSize );

        if (pucSignerCert == NULL) {
            eResult = kOTA_Err_BadSignerCert;
        } else {
            const uint8_t * pucFlashAddr = &pcProgImageBankStart[pxCurOTADesc->ulLowImageOffset ]; /* Image descriptor is not part of the image. */
            CRYPTO_SignatureVerificationUpdate( pvSigVerifyContext, pucFlashAddr,
                                                pxCurOTADesc->ulHighImageOffset - pxCurOTADesc->ulLowImageOffset );
            if( CRYPTO_SignatureVerificationFinal( pvSigVerifyContext, ( char * ) pucSignerCert, ulSignerCertSize,
                    C->pSignature->data, C->pSignature->size) == pdFALSE) {
                eResult = kOTA_Err_SignatureCheckFailed;

                /* Erase the image as signature verification failed.*/
                if (AWS_FlashEraseUpdateBank() == (bool) pdFALSE) {
                    OTA_LOG_L1( "[%s] Error: Failed to erase the flash !\r\n", OTA_METHOD_NAME );
                }
            } else {
                eResult = kOTA_Err_None;
            }
        }
    }

    /* Free the signer certificate that we now own after otaPal_ReadAndAssumeCertificate(). */
    if (pucSignerCert != NULL) {
        vPortFree( pucSignerCert );
    }

    return eResult;   
}


static CK_RV prvGetCertificateHandle( CK_FUNCTION_LIST_PTR pxFunctionList,
                                      CK_SESSION_HANDLE xSession,
                                      const char * pcLabelName,
        CK_OBJECT_HANDLE_PTR pxCertHandle) {
    CK_ATTRIBUTE xTemplate;
    CK_RV xResult = CKR_OK;
    CK_ULONG ulCount = 0;
    CK_BBOOL xFindInit = CK_FALSE;

    /* Get the certificate handle. */
    if (0 == xResult) {
        xTemplate.type = CKA_LABEL;
        xTemplate.ulValueLen = strlen( pcLabelName ) + 1;
        xTemplate.pValue = ( char * ) pcLabelName;
        xResult = pxFunctionList->C_FindObjectsInit( xSession, &xTemplate, 1 );
    }

    if (0 == xResult) {
        xFindInit = CK_TRUE;
        xResult = pxFunctionList->C_FindObjects( xSession,
                                                 ( CK_OBJECT_HANDLE_PTR ) pxCertHandle,
                                                 1,
                                                 &ulCount );
    }

    if (CK_TRUE == xFindInit) {
        xResult = pxFunctionList->C_FindObjectsFinal( xSession );
    }

    return xResult;
}

/* Note that this function mallocs a buffer for the certificate to reside in,
 * and it is the responsibility of the caller to free the buffer. */
static CK_RV prvGetCertificate( const char * pcLabelName,
                                uint8_t ** ppucData,
        uint32_t * pulDataSize) {
    /* Find the certificate */
    CK_OBJECT_HANDLE xHandle;
    CK_RV xResult;
    CK_FUNCTION_LIST_PTR xFunctionList;
    CK_SLOT_ID xSlotId;
    CK_ULONG xCount = 1;
    CK_SESSION_HANDLE xSession;
    CK_ATTRIBUTE xTemplate = { 0 };
    uint8_t * pucCert = NULL;
    CK_BBOOL xSessionOpen = CK_FALSE;

    xResult = C_GetFunctionList( &xFunctionList );

    if (CKR_OK == xResult) {
        xResult = xFunctionList->C_Initialize( NULL );
    }

    if ((CKR_OK == xResult) || (CKR_CRYPTOKI_ALREADY_INITIALIZED == xResult)) {
        xResult = xFunctionList->C_GetSlotList( CK_TRUE, &xSlotId, &xCount );
    }

    if (CKR_OK == xResult) {
        xResult = xFunctionList->C_OpenSession( xSlotId, CKF_SERIAL_SESSION, NULL, NULL, &xSession );
    }

    if (CKR_OK == xResult) {
        xSessionOpen = CK_TRUE;
        xResult = prvGetCertificateHandle( xFunctionList, xSession, pcLabelName, &xHandle );
    }

    if ((xHandle != 0) && (xResult == CKR_OK)) /* 0 is an invalid handle */ {
        /* Get the length of the certificate */
        xTemplate.type = CKA_VALUE;
        xTemplate.pValue = NULL;
        xResult = xFunctionList->C_GetAttributeValue( xSession, xHandle, &xTemplate, xCount );

        if (xResult == CKR_OK) {
            pucCert = pvPortMalloc( xTemplate.ulValueLen );
        }

        if ((xResult == CKR_OK) && (pucCert == NULL)) {
            xResult = CKR_HOST_MEMORY;
        }

        if (xResult == CKR_OK) {
            xTemplate.pValue = pucCert;
            xResult = xFunctionList->C_GetAttributeValue( xSession, xHandle, &xTemplate, xCount );

            if (xResult == CKR_OK) {
                *ppucData = pucCert;
                *pulDataSize = xTemplate.ulValueLen;
            } else {
                vPortFree( pucCert );
            }
        }
    } else /* Certificate was not found. */ {
        *ppucData = NULL;
        *pulDataSize = 0;
    }

    if (xSessionOpen == CK_TRUE) {
        ( void ) xFunctionList->C_CloseSession( xSession );
    }

    return xResult;
}

/* Read the specified signer certificate from the filesystem into a local buffer. The
 * allocated memory becomes the property of the caller who is responsible for freeing it.
 */
static uint8_t * otaPal_ReadAndAssumeCertificate( const uint8_t * const pucCertName,
        uint32_t * const ulSignerCertSize) {
    DEFINE_OTA_METHOD_NAME( "otaPal_ReadAndAssumeCertificate" );

    uint8_t * pucCertData;
    uint32_t ulCertSize;
    uint8_t * pucSignerCert = NULL;
    CK_RV xResult;

    xResult = prvGetCertificate( ( const char * ) pucCertName, &pucSignerCert, ulSignerCertSize );

    if ((xResult == CKR_OK) && (pucSignerCert != NULL)) {
        OTA_LOG_L1( "[%s] Using cert with label: %s OK\r\n", OTA_METHOD_NAME, ( const char * ) pucCertName );
    } else {
        OTA_LOG_L1( "[%s] No such certificate file: %s. Using aws_ota_codesigner_certificate.h.\r\n", OTA_METHOD_NAME,
                    ( const char * ) pucCertName );
        /* Allocate memory for the signer certificate plus a terminating zero so we can copy it and return to the caller. */
        ulCertSize = sizeof( signingcredentialSIGNING_CERTIFICATE_PEM );
        pucSignerCert = pvPortMalloc( ulCertSize + 1 );                       /*lint !e9029 !e9079 !e838 malloc proto requires void*. */
        pucCertData = ( uint8_t * ) signingcredentialSIGNING_CERTIFICATE_PEM; /*lint !e9005 we don't modify the cert but it could be set by PKCS11 so it's not const. */

        if (pucSignerCert != NULL) {
            memcpy( pucSignerCert, pucCertData, ulCertSize );
            /* The crypto code requires the terminating zero to be part of the length so add 1 to the size. */
            pucSignerCert[ ulCertSize ] = 0U;
            *ulSignerCertSize = ulCertSize + 1U;
        } else {
            OTA_LOG_L1( "[%s] Error: No memory for certificate of size %d!\r\n", OTA_METHOD_NAME, ulCertSize );
        }       
    }

    return pucSignerCert;
}


/* Reset the device. */

OtaPalStatus_t otaPal_ResetDevice( OtaFileContext_t * const pFileContext ) {
    volatile uint32_t temp =0;
    DEFINE_OTA_METHOD_NAME( "otaPal_ResetDevice" );

    OTA_LOG_L1( "[%s] Resetting the device.\r\n", OTA_METHOD_NAME );

    NVIC_SystemReset();
    /* Short delay for debug log output before reset. */
    vTaskDelay( OTA_HALF_SECOND_DELAY );


    /* We shouldn't actually get here if the board supports the auto reset.
     * But, it doesn't hurt anything if we do although someone will need to
     * reset the device for the new image to boot. */
    return temp;
}


/* Activate the new MCU image by resetting the device. */

OtaPalStatus_t otaPal_ActivateNewImage (OtaFileContext_t * const pFileContext ) {
    DEFINE_OTA_METHOD_NAME( "otaPal_ActivateNewImage" );

    OTA_LOG_L1( "[%s] Activating the new MCU image.\r\n", OTA_METHOD_NAME );
    return otaPal_ResetDevice(pFileContext);
}

/* Platform specific handling of the last transferred OTA file.
 * Commit the image if the state == OtaImageStateAccepted.
 */
OtaPalStatus_t otaPal_SetPlatformImageState(OtaFileContext_t * const pFileContext,
                                                            OtaImageState_t eState) {
    DEFINE_OTA_METHOD_NAME( "otaPal_SetPlatformImageState" );

    BootImageDescriptor_t xDescCopy;
    OtaPalStatus_t eResult = kOTA_Err_Uninitialized;

    /* Descriptor handle for the image being executed, which is always the lower bank. */
    const BootImageDescriptor_t * pxAppImgDesc;
    pxAppImgDesc = ( const BootImageDescriptor_t * ) ( pcFlashLowerBankStart+ ulFlashImageMaxSize ); /*lint !e923 !e9027 !e9029 !e9033 !e9079 !e9078 !e9087 Please see earlier lint comment header. */
    xDescCopy = *pxAppImgDesc;                                                              /* Copy image descriptor from flash into RAM struct. */

    /* This should be an image launched in self test mode! */
    if (xDescCopy.xImgHeader.ucImgFlags == AWS_BOOT_FLAG_IMG_PENDING_COMMIT) {
        if (eState == OtaImageStateAccepted) {
            /* Mark the image as valid */
            xDescCopy.xImgHeader.ucImgFlags = AWS_BOOT_FLAG_IMG_VALID;

            if( AWS_NVM_WriteDescriptor( (uint8_t *)pxAppImgDesc, (uint8_t *)&xDescCopy,
                    sizeof ( xDescCopy)) == (bool) pdTRUE) {
                OTA_LOG_L1( "[%s] Accepted and committed final image.\r\n", OTA_METHOD_NAME );

                /* Disable the watchdog timer. */
                prvPAL_WatchdogDisable();

                /* We always execute from the lower bank and self-test is good, we should erase the older
                 * version of the firmware by doing bank erase on upper bank. */

                eResult = kOTA_Err_None;
            } else {
                OTA_LOG_L1( "[%s] Accepted final image but commit failed (%d).\r\n", OTA_METHOD_NAME,
                            MCHP_ERR_FLASH_WRITE_FAIL );
                eResult = ( uint32_t ) kOTA_Err_CommitFailed | ( ( ( uint32_t ) MCHP_ERR_FLASH_WRITE_FAIL ) & ( uint32_t ) kOTA_PAL_ErrMask );
            }
        } else if (eState == OtaImageStateRejected) {
            /* Mark the image as invalid */
            xDescCopy.xImgHeader.ucImgFlags = AWS_BOOT_FLAG_IMG_INVALID;

            if( AWS_NVM_WriteDescriptor( (uint8_t *)pxAppImgDesc, (uint8_t *)&xDescCopy,
                    sizeof ( xDescCopy)) == (bool) pdTRUE) {
                OTA_LOG_L1( "[%s] Rejected image.\r\n", OTA_METHOD_NAME );

                eResult = kOTA_Err_None;
            } else {
                OTA_LOG_L1( "[%s] Failed updating the flags.(%d).\r\n", OTA_METHOD_NAME,
                            MCHP_ERR_FLASH_WRITE_FAIL );
                eResult = ( uint32_t ) kOTA_Err_RejectFailed | ( ( ( uint32_t ) MCHP_ERR_FLASH_WRITE_FAIL ) & ( uint32_t ) kOTA_PAL_ErrMask );
            }
        } else if (eState == OtaImageStateAborted) {
            /* Mark the image as invalid */
            xDescCopy.xImgHeader.ucImgFlags = AWS_BOOT_FLAG_IMG_INVALID;

            if( AWS_NVM_WriteDescriptor( (uint8_t *)pxAppImgDesc, (uint8_t *)&xDescCopy,
                                      sizeof( xDescCopy ) ) == ( bool ) pdTRUE )
            
            {
                OTA_LOG_L1( "[%s] Aborted image.\r\n", OTA_METHOD_NAME );

                eResult = kOTA_Err_None;
            } else {
                OTA_LOG_L1( "[%s] Failed updating the flags.(%d).\r\n", OTA_METHOD_NAME,
                            MCHP_ERR_FLASH_WRITE_FAIL );
                eResult = ( uint32_t ) kOTA_Err_AbortFailed | ( ( ( uint32_t ) MCHP_ERR_FLASH_WRITE_FAIL ) & ( uint32_t ) kOTA_PAL_ErrMask );
            }
        } else if (eState == OtaImageStateTesting) {
            eResult = kOTA_Err_None;
        } else {
            OTA_LOG_L1( "[%s] Unknown state received %d.\r\n", OTA_METHOD_NAME, ( int32_t ) eState );
            eResult = kOTA_Err_BadImageState;
        }
    } else {
        /* Not in self-test mode so get the descriptor for image in upper bank. */
        pxAppImgDesc = ( const BootImageDescriptor_t * ) ( pcProgImageBankStart + ulFlashImageMaxSize);
        xDescCopy = *pxAppImgDesc;

        if (eState == OtaImageStateAccepted) {
            /* We are not in self-test mode so can not set the image in upper bank as valid.  */
            OTA_LOG_L1( "[%s] Not in commit pending so can not mark image valid (%d).\r\n", OTA_METHOD_NAME,
                        MCHP_ERR_NOT_PENDING_COMMIT );
            eResult = ( uint32_t ) kOTA_Err_CommitFailed | ( ( ( uint32_t ) MCHP_ERR_NOT_PENDING_COMMIT ) & ( uint32_t ) kOTA_PAL_ErrMask );
        } else if (eState == OtaImageStateRejected) {
            OTA_LOG_L1( "[%s] Rejected image.\r\n", OTA_METHOD_NAME );

              
            xDescCopy.xImgHeader.ucImgFlags = AWS_BOOT_FLAG_IMG_INVALID;

            if( AWS_NVM_WriteDescriptor( (uint8_t *)pxAppImgDesc, (uint8_t *)&xDescCopy,
                                      sizeof( xDescCopy ) ) == ( bool ) pdFALSE )
            
            {
                eResult = kOTA_Err_RejectFailed;
            }
            else

            /* The OTA on program image bank (upper bank) is rejected so erase the bank.  */
                eResult = kOTA_Err_None;
        }
        else if( eState == OtaImageStateAborted )
        {
            OTA_LOG_L1( "[%s] Aborted image.\r\n", OTA_METHOD_NAME );

            /* The OTA on program image bank (upper bank) is aborted so erase the bank.  */
            if( AWS_FlashEraseUpdateBank() == ( bool ) pdFALSE )
            {
                OTA_LOG_L1( "[%s] Error: Failed to erase the flash! (%d).\r\n", OTA_METHOD_NAME,
                            MCHP_ERR_FLASH_ERASE_FAIL );
                eResult = ( uint32_t ) kOTA_Err_AbortFailed | ( ( ( uint32_t ) MCHP_ERR_FLASH_ERASE_FAIL ) & ( uint32_t ) kOTA_PAL_ErrMask );
            }
            else
            {
                eResult = kOTA_Err_None;
            }
        }
        else if( eState == OtaImageStateTesting )
        {
            eResult = kOTA_Err_None;
        }
        else
        {
            eResult = kOTA_Err_BadImageState;
        }
    }

    return eResult;
}

/* Get the state of the currently running image.
 *
 * For the Microchip PIC32MZ, this reads the flag bits of the MCU image
 * header and determines the appropriate state based on that.
 *
 * We read this at OTA_Init time so we can tell if the MCU image is in self
 * test mode. If it is, we expect a successful connection to the OTA services
 * within a reasonable amount of time. If we don't satisfy that requirement,
 * we assume there is something wrong with the firmware and reset the device,
 * causing it to rollback to the previous code.
 */
OtaPalImageState_t otaPal_GetPlatformImageState(OtaFileContext_t * const pFileContext) {
    BootImageDescriptor_t xDescCopy;
    OtaPalImageState_t eImageState = OtaPalImageStateInvalid;
    const BootImageDescriptor_t * pxAppImgDesc;
    DEFINE_OTA_METHOD_NAME("otaPal_GetPlatformImageState");

    pxAppImgDesc = (const BootImageDescriptor_t *) (pcFlashLowerBankStart + ulFlashImageMaxSize); /*lint !e923 !e9027 !e9029 !e9033 !e9079 !e9078 !e9087 Please see earlier lint comment header. */
    xDescCopy = *pxAppImgDesc;
    OTA_LOG_L1("[%s] Get Platform state (0x%x) at 0x%x.\r\n", OTA_METHOD_NAME,
            pxAppImgDesc->xImgHeader.ucImgFlags, pxAppImgDesc);

    /**
     *  Check if valid magic code is present for the application image in lower bank.
     */
    if( memcmp( pxAppImgDesc->xImgHeader.cImgSignature,
                AWS_BOOT_IMAGE_SIGNATURE,
                AWS_BOOT_IMAGE_SIGNATURE_SIZE ) == 0 )
    {
        if( xDescCopy.xImgHeader.ucImgFlags == AWS_BOOT_FLAG_IMG_PENDING_COMMIT )
        {
            /* Pending Commit means we're in the Self Test phase. */
            eImageState = OtaPalImageStatePendingCommit;
        }
        else
        {
            /* The commit pending flag for application in lower bank is not set so we are not in self-test phase
             * so use the header flags from program bank(upper bank). */
            pxAppImgDesc = ( const BootImageDescriptor_t * ) ( pcProgImageBankStart + ulFlashImageMaxSize);
            xDescCopy = *pxAppImgDesc;

            /**
             *  Check if valid magic code is present for the application image in upper bank.
             */
            if( memcmp( pxAppImgDesc->xImgHeader.cImgSignature,
                        AWS_BOOT_IMAGE_SIGNATURE,
                        AWS_BOOT_IMAGE_SIGNATURE_SIZE ) == 0 )
            {
                switch( xDescCopy.xImgHeader.ucImgFlags )
                {
                    case AWS_BOOT_FLAG_IMG_PENDING_COMMIT:
                        eImageState = OtaPalImageStatePendingCommit;
                        break;

                    case AWS_BOOT_FLAG_IMG_VALID:
                    case AWS_BOOT_FLAG_IMG_NEW:
                        eImageState = OtaPalImageStateValid;
                        break;

                    default:
                        eImageState = OtaPalImageStateInvalid;
                        break;
                }
            }
        }
    }

    return eImageState;
}

/* Provide access to private members for testing. */
#ifdef AMAZON_FREERTOS_ENABLE_UNIT_TESTS
    #include "aws_ota_pal_test_access_define.h"
#endif
