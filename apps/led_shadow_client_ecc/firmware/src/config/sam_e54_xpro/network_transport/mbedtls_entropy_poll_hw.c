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
        uint32_t rand = TRNG_ReadData();

        size_t copy_len = (len - generated >= sizeof(rand)) ? sizeof(rand) : (len - generated);
        (void)memcpy(output + generated, &rand, copy_len); //unused return value
        generated += copy_len;
    }

    *olen = generated;
    return 0;
}