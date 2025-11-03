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

#include <string.h>
#include "definitions.h" 
#include "mbedtls/library/entropy_poll.h"

//brief Entropy poll callback for a hardware source
int mbedtls_hardware_poll(void *data,
                          unsigned char *output, size_t len, size_t *olen)
{
    (void)data;

    size_t generated = 0;

    while (generated < len) {
        uint32_t random_val = TRNG_ReadData();

        size_t copy_len = (len - generated >= sizeof(random_val)) ? sizeof(random_val) : (len - generated);
        (void)memcpy( (void *)(output + generated), (const void *)(&random_val), copy_len); /* unused return value */
        generated += copy_len;
    }

    *olen = generated;
    return 0;
}