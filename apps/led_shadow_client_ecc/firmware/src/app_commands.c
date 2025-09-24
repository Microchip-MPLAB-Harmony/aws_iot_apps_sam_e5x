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


#include "user.h"

#ifdef APP_CMD_ENABLE

#include "system/console/sys_console.h"
#include "system/command/sys_command.h"
#include "cryptoauthlib.h"
#include "atcacert/atcacert_pem.h"
#include "atcacert/atcacert_host_hw.h"
#include "tng/tng_atca.h"
#include "tng/tng_atcacert_client.h"

uint8_t g_root_cert[1024];
size_t g_root_cert_size;

uint8_t g_signer_cert[1024];
size_t g_signer_cert_size;

uint8_t g_device_cert[1024];
size_t g_device_cert_size;

extern ATCAIfaceCfg atecc608_0_init_data;

static void AWS_Read_Cert( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv );

static const SYS_CMD_DESCRIPTOR userCmdTbl[] =
{
    { "getcert",    AWS_Read_Cert,   ": Read Certificate from ATECC608-TNGTLS device"              },
};

ATCA_STATUS print_cert_pem_format(uint8_t* g_cert, size_t g_cert_size)
{
    ATCA_STATUS status;
    char g_cert_pem[1024] = {0};
    size_t g_cert_size_pem = 1024;

    status = atcacert_encode_pem_cert(g_cert, g_cert_size, g_cert_pem, &g_cert_size_pem);
    if (status != ATCACERT_E_SUCCESS)
    {
        SYS_CONSOLE_PRINT("Encoding PEM certificate failed with an error %d\r\n",status);
        return status;
    }
    
    SYS_CONSOLE_PRINT("%s\r\n",g_cert_pem);
    return status;
}

static void AWS_Read_Cert( SYS_CMD_DEVICE_NODE * pCmdIO, int argc, char ** argv )
{
    ATCA_STATUS status;
	int i = -1;
	
	if(argc != 2)
	{
		SYS_CONSOLE_MESSAGE( "Invalie # of params; Should be getcert <cert_type - 0 (Root Cert), 1 (Signer Cert), 2 (Device Cert)>\r\n" );
		return;
	}
	
	i = atoi(argv[1]);

    status = atcab_init(&atecc608_0_init_data);
	
	switch(i)
	{
		case 0:
		{
			tng_atcacert_root_cert_size(&g_root_cert_size);
			if((status = tng_atcacert_root_cert(g_root_cert, &g_root_cert_size)) != ATCACERT_E_SUCCESS)
			{
				SYS_CONSOLE_PRINT("Root certificate loading failed with an error %d\r\n",status);
				break;
			}
			SYS_CONSOLE_PRINT("Root Certificate loading from device with Size = %d\r\n", g_root_cert_size);
			
			if(print_cert_pem_format(g_root_cert, g_root_cert_size) != ATCACERT_E_SUCCESS)
			{
				break;
			}
		}
			break;

		case 1:
		{
			tng_atcacert_max_signer_cert_size(&g_signer_cert_size);
			if((status = tng_atcacert_read_signer_cert(g_signer_cert, &g_signer_cert_size)) != ATCACERT_E_SUCCESS)
			{
				SYS_CONSOLE_PRINT("Signer Certificate loading failed with an error %d\r\n",status);
				break;
			}
			SYS_CONSOLE_PRINT("Signer Certificate loading from device with Size = %d\r\n", g_signer_cert_size);
			if(print_cert_pem_format(g_signer_cert, g_signer_cert_size) != ATCACERT_E_SUCCESS)
			{
				break;
			}
		}
			break;
			
		case 2:
		{
			tng_atcacert_max_signer_cert_size(&g_signer_cert_size);
			if((status = tng_atcacert_read_signer_cert(g_signer_cert, &g_signer_cert_size)) != ATCACERT_E_SUCCESS)
			{
				SYS_CONSOLE_PRINT("Signer Certificate loading failed with an error %d\r\n",status);
				break;
			}

			tng_atcacert_max_device_cert_size(&g_device_cert_size);
			if((status = tng_atcacert_read_device_cert(g_device_cert, &g_device_cert_size, g_signer_cert)) != ATCACERT_E_SUCCESS)
			{
				SYS_CONSOLE_PRINT("Device Certificate loading failed with an error %d\r\n", status);
			}
			SYS_CONSOLE_PRINT("Device Certificate loading from device with Size = %d\r\n", g_device_cert_size);
			if(print_cert_pem_format(g_device_cert, g_device_cert_size) != ATCACERT_E_SUCCESS)
			{
				break;
			}
		}
			break;
			

		default:
			SYS_CONSOLE_PRINT( "Invalid Cert Type %d\r\n", i);
			break;
	}
//	atcab_release();
}

void AWS_Add_Commands(void)
{
	/* create command group */
	if( !SYS_CMD_ADDGRP( userCmdTbl, sizeof( userCmdTbl ) / sizeof( *userCmdTbl ), "user", ": user commands" ) )
	{
		SYS_CONSOLE_MESSAGE( "Failed to create MAC Commands\r\n" );
	}
}

#endif
