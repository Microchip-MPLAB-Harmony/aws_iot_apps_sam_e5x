#include <stddef.h>     // For size_t

#include "FreeRTOS.h"
#include "task.h"
#include "portable.h"

void *mbedtls_platform_calloc(size_t nmemb, size_t size)
{
    return pvPortCalloc(nmemb, size);  
}

void mbedtls_platform_free(void *ptr)
{
    vPortFree(ptr);                    
}
