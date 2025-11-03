#ifndef NETWORK_CONTEXT_HELPER_H
#define NETWORK_CONTEXT_HELPER_H

#include "transport_mbedtls_pkcs11.h"

struct NetworkContext
{
    TlsTransportParams_t * pParams;
};

#endif /*NETWORK_CONTEXT_HELPER_H*/