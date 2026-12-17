// The build configuration of Mbed TLS for the co-op pair link (runtime/coop_link.c): DTLS 1.2 with one cipher suite,
// TLS-ECJPAKE-WITH-AES-128-CCM-8. It is a shortened form of Mbed TLS's own configs/config-thread.h, and it stands in
// for the library's include/mbedtls/mbedtls_config.h, which is not copied: deps/mbedtls comes first on the include
// path.
// Left out: certificates, TLS over TCP, renegotiation, the cookies (the co-op hub proves a joiner's address), the
// library's random generator (the link hands it the OS's), its clock, files and sockets.
#ifndef XCX_MBEDTLS_CONFIG_H
#define XCX_MBEDTLS_CONFIG_H

#define MBEDTLS_HAVE_ASM

#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_SRV_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_SSL_PROTO_DTLS
#define MBEDTLS_SSL_DTLS_ANTI_REPLAY
#define MBEDTLS_SSL_EXTENDED_MASTER_SECRET
#define MBEDTLS_SSL_ALL_ALERT_MESSAGES   // a game whose secret differs is told so, instead of waiting in vain
#define MBEDTLS_KEY_EXCHANGE_ECJPAKE_ENABLED
#define MBEDTLS_SSL_CIPHERSUITES MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8

#define MBEDTLS_ECJPAKE_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_MPI_MAX_SIZE 32

#define MBEDTLS_AES_C
#define MBEDTLS_AESNI_C
#define MBEDTLS_CCM_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_MD_C
#define MBEDTLS_SHA256_C

#define MBEDTLS_PLATFORM_C

// A record is one co-op datagram, at most 1,200 bytes; the default is 16 KiB for each direction.
#define MBEDTLS_SSL_IN_CONTENT_LEN 2048
#define MBEDTLS_SSL_OUT_CONTENT_LEN 2048
#define MBEDTLS_SSL_DTLS_MAX_BUFFERING 8192

#endif
