#define HL_NAME(n) ssl_##n

#include <hl.h>
#ifdef HL_WIN
#undef _GUID
#include <winsock2.h>
#include <wincrypt.h>
#else
#include <sys/socket.h>
#include <strings.h>
#include <errno.h>
typedef int SOCKET;
#endif

#include <stdio.h>
#include <string.h>

#if defined(HL_MAC) || defined(HL_IOS)
#include <Security/Security.h>
#endif

#define SOCKET_ERROR (-1)
#define NRETRYS	20

#include "mbedtls/error.h"
#include "mbedtls/md.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509.h"
#include "mbedtls/ssl.h"
#include "mbedtls/oid.h"
#if MBEDTLS_VERSION_MAJOR < 4
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#endif

#ifdef MBEDTLS_PSA_CRYPTO_C
#include <psa/crypto.h>
#endif

#ifdef HL_CONSOLE
mbedtls_x509_crt *hl_init_cert_chain();
#endif

#ifndef MSG_NOSIGNAL
#	define MSG_NOSIGNAL 0
#endif

// Duplicate from socket.c
typedef struct _hl_socket {
	SOCKET sock;
} hl_socket;

typedef struct _hl_ssl_cert hl_ssl_cert;
struct _hl_ssl_cert {
	void(*finalize)(hl_ssl_cert *);
	mbedtls_x509_crt *c;
};

typedef struct _hl_ssl_pkey hl_ssl_pkey;
struct _hl_ssl_pkey {
	void(*finalize)(hl_ssl_pkey *);
	mbedtls_pk_context *k;
};

#define _SOCK	_ABSTRACT(hl_socket)
#define TSSL _ABSTRACT(mbedtls_ssl_context)
#define TCONF _ABSTRACT(mbedtls_ssl_config)
#define TCERT _ABSTRACT(hl_ssl_cert)
#define TPKEY _ABSTRACT(hl_ssl_pkey)

static bool ssl_init_done = false;
#if MBEDTLS_VERSION_MAJOR < 4
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context ctr_drbg;
#endif

static bool is_ssl_blocking( int r ) {
	return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE;
}

static int ssl_block_error( int r ) {
	return is_ssl_blocking(r) ? -1 : -2;
}

// A TLS 1.3 server sends session tickets after the handshake. Mbed TLS 4 (and 3.6 when asked to)
// answers the read or write that meets one with this code, which is not an error: the call is to
// be made again. Answered as an error it reads as the end of the stream to the caller.
static bool is_ssl_ticket( int r ) {
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
	return r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET;
#else
	return false;
#endif
}

#ifdef HL_IOS
// iOS has no call that lists the system's root certificates (SecTrustCopyAnchorCertificates, which
// cert_load_defaults uses on the Mac, is macOS only), so a client there has no CA chain to give
// Mbed TLS and every verified handshake failed. Instead the system is asked whether it trusts the
// chain the peer sent: a config that requires verification (conf_set_verify) is marked with this
// callback and set to "optional", so the handshake completes and records what Mbed TLS found, and
// ssl_handshake then accepts the peer only when Mbed TLS found nothing wrong, or nothing but the
// missing trust anchor and the system's trust store vouches for the chain.
static int ios_verify_marker( void *p, mbedtls_x509_crt *crt, int depth, uint32_t *flags ) {
	return 0;
}

// The peer's chain as sent, judged by the system as a TLS server's. The name is not checked here:
// Mbed TLS checks it against ssl_set_hostname and reports a mismatch in the verify result.
static bool ios_system_trusts( mbedtls_ssl_context *ssl ) {
	const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(ssl);
	CFMutableArrayRef certs;
	SecPolicyRef policy;
	SecTrustRef trust = NULL;
	bool ok = false;
	if( crt == NULL )
		return false;
	certs = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
	for( ; crt != NULL; crt = crt->next ) {
		CFDataRef der = CFDataCreate(kCFAllocatorDefault, crt->raw.p, (CFIndex)crt->raw.len);
		SecCertificateRef c = der ? SecCertificateCreateWithData(kCFAllocatorDefault, der) : NULL;
		if( der ) CFRelease(der);
		if( c == NULL ) {
			CFRelease(certs);
			return false;
		}
		CFArrayAppendValue(certs, c);
		CFRelease(c);
	}
	policy = SecPolicyCreateSSL(true, NULL);
	if( SecTrustCreateWithCertificates(certs, policy, &trust) == errSecSuccess && trust != NULL ) {
		hl_blocking(true);
		ok = SecTrustEvaluateWithError(trust, NULL);
		hl_blocking(false);
	}
	if( trust ) CFRelease(trust);
	CFRelease(policy);
	CFRelease(certs);
	return ok;
}
#endif

static void cert_finalize(hl_ssl_cert *c) {
	mbedtls_x509_crt_free(c->c);
	free(c->c);
	c->c = NULL;
}

static void pkey_finalize(hl_ssl_pkey *k) {
	mbedtls_pk_free(k->k);
	free(k->k);
	k->k = NULL;
}

static int ssl_error(int ret) {
	char buf[128];
	uchar buf16[128];
	mbedtls_strerror(ret, buf, sizeof(buf));
	hl_from_utf8(buf16, (int)strlen(buf), buf);
	hl_error("%s",buf16);
	return ret;
}

HL_PRIM mbedtls_ssl_context *HL_NAME(ssl_new)(mbedtls_ssl_config *config) {
	int ret;
	mbedtls_ssl_context *ssl;
	ssl = (mbedtls_ssl_context *)hl_gc_alloc_noptr(sizeof(mbedtls_ssl_context));
	mbedtls_ssl_init(ssl);
	if ((ret = mbedtls_ssl_setup(ssl, config)) != 0) {
		mbedtls_ssl_free(ssl);
		ssl_error(ret);
		return NULL;
	}
	return ssl;
}

HL_PRIM void HL_NAME(ssl_close)(mbedtls_ssl_context *ssl) {
	mbedtls_ssl_free(ssl);
}

HL_PRIM int HL_NAME(ssl_handshake)(mbedtls_ssl_context *ssl) {
	int r;
	r = mbedtls_ssl_handshake(ssl);
	if( is_ssl_blocking(r) )
		return -1;
	if( r == MBEDTLS_ERR_SSL_CONN_EOF )
		return -2;
#ifdef HL_IOS
	if( r == 0 && ssl->MBEDTLS_PRIVATE(conf)->MBEDTLS_PRIVATE(f_vrfy) == ios_verify_marker ) {
		uint32_t flags = mbedtls_ssl_get_verify_result(ssl);
		if( flags != 0 && !(flags == MBEDTLS_X509_BADCERT_NOT_TRUSTED && ios_system_trusts(ssl)) )
			return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
	}
#endif
	return r;
}


static bool is_block_error() {
#ifdef HL_WIN
	int err = WSAGetLastError();
	if (err == WSAEWOULDBLOCK || err == WSAEALREADY || err == WSAETIMEDOUT)
#else
	if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EALREADY)
#endif
		return true;
	return false;
}

static int net_read(void *fd, unsigned char *buf, size_t len) {
	int r;
	hl_blocking(true);
	r = recv((SOCKET)(int_val)fd, (char *)buf, (int)len, MSG_NOSIGNAL);
	hl_blocking(false);
	if( r == SOCKET_ERROR && is_block_error() )
		return MBEDTLS_ERR_SSL_WANT_READ;
	return r;
}

static int net_write(void *fd, const unsigned char *buf, size_t len) {
	// Blocking, as net_read is: a peer that stops reading would otherwise hold up the garbage
	// collector, and with it every other thread.
	int r;
	bool again;
	hl_blocking(true);
	r = send((SOCKET)(int_val)fd, (char *)buf, (int)len, MSG_NOSIGNAL);
	again = r == SOCKET_ERROR && is_block_error(); // before hl_blocking can change the error
	hl_blocking(false);
	return again ? MBEDTLS_ERR_SSL_WANT_WRITE : r;
}

HL_PRIM void HL_NAME(ssl_set_socket)(mbedtls_ssl_context *ssl, hl_socket *socket) {
	mbedtls_ssl_set_bio(ssl, (void*)(int_val)socket->sock, net_write, net_read, NULL);
}

static int arr_read( void *arr, unsigned char *buf, size_t len ) {
	int r = ((int (*)(vdynamic*,unsigned char*,int))hl_aptr(arr,vclosure*)[1]->fun)( hl_aptr(arr,vdynamic*)[0], buf, (int)len );
	if( r == -2 ) return MBEDTLS_ERR_SSL_WANT_READ;
	return r;
}

static int arr_write( void *arr, const unsigned char *buf, size_t len ) {
	int r = ((int (*)(vdynamic*,const unsigned char*,int))hl_aptr(arr,vclosure*)[2]->fun)( hl_aptr(arr,vdynamic*)[0], buf, (int)len );
	if( r == -2 ) return MBEDTLS_ERR_SSL_WANT_WRITE;
	return r;
}

HL_PRIM void HL_NAME(ssl_set_bio)( mbedtls_ssl_context *ssl, varray *ctx ) {
	mbedtls_ssl_set_bio(ssl, ctx, arr_write, arr_read, NULL);	
}

HL_PRIM void HL_NAME(ssl_set_hostname)(mbedtls_ssl_context *ssl, vbyte *hostname) {
	int ret;
	if ((ret = mbedtls_ssl_set_hostname(ssl, (char*)hostname)) != 0)
		ssl_error(ret);
}

HL_PRIM hl_ssl_cert *HL_NAME(ssl_get_peer_certificate)(mbedtls_ssl_context *ssl) {
	hl_ssl_cert *cert = (hl_ssl_cert*)hl_gc_alloc_noptr(sizeof(hl_ssl_cert));
	cert->c = (mbedtls_x509_crt*)mbedtls_ssl_get_peer_cert(ssl);
	return cert;
}

DEFINE_PRIM(TSSL, ssl_new, TCONF);
DEFINE_PRIM(_VOID, ssl_close, TSSL);
DEFINE_PRIM(_I32, ssl_handshake, TSSL);
DEFINE_PRIM(_VOID, ssl_set_bio, TSSL _DYN);
DEFINE_PRIM(_VOID, ssl_set_socket, TSSL _SOCK);
DEFINE_PRIM(_VOID, ssl_set_hostname, TSSL _BYTES);
DEFINE_PRIM(TCERT, ssl_get_peer_certificate, TSSL);

HL_PRIM int HL_NAME(ssl_send_char)(mbedtls_ssl_context *ssl, int c) {
	unsigned char cc;
	int r;
	cc = (unsigned char)c;
	do r = mbedtls_ssl_write(ssl, &cc, 1); while( is_ssl_ticket(r) );
	if( r < 0 )
		return ssl_block_error(r);
	return 1;
}

HL_PRIM int HL_NAME(ssl_send)(mbedtls_ssl_context *ssl, vbyte *buf, int pos, int len) {
	int r;
	do r = mbedtls_ssl_write(ssl, (const unsigned char *)buf + pos, len); while( is_ssl_ticket(r) );
	if( r < 0 ) 
		return ssl_block_error(r);
	return r;
}

HL_PRIM int HL_NAME(ssl_recv_char)(mbedtls_ssl_context *ssl) {
	unsigned char c;
	int ret;
	do ret = mbedtls_ssl_read(ssl, &c, 1); while( is_ssl_ticket(ret) );
	if( ret != 1 )
		return ssl_block_error(ret);
	return c;
}

HL_PRIM int HL_NAME(ssl_recv)(mbedtls_ssl_context *ssl, vbyte *buf, int pos, int len) {
	int ret;
	do ret = mbedtls_ssl_read(ssl, (unsigned char*)buf+pos, len); while( is_ssl_ticket(ret) );
	if( ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY )
		return 0;
	if( ret < 0 )
		return ssl_block_error(ret);
	return ret;
}

DEFINE_PRIM(_I32, ssl_send_char, TSSL _I32);
DEFINE_PRIM(_I32, ssl_send, TSSL _BYTES _I32 _I32);
DEFINE_PRIM(_I32, ssl_recv_char, TSSL);
DEFINE_PRIM(_I32, ssl_recv, TSSL _BYTES _I32 _I32);

HL_PRIM mbedtls_ssl_config *HL_NAME(conf_new)(bool server) {
	int ret;
	mbedtls_ssl_config *conf;
	conf = (mbedtls_ssl_config *)hl_gc_alloc_noptr(sizeof(mbedtls_ssl_config));
	mbedtls_ssl_config_init(conf);
	if ((ret = mbedtls_ssl_config_defaults(conf, server ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT,
		MBEDTLS_SSL_TRANSPORT_STREAM, 0)) != 0) {
		mbedtls_ssl_config_free(conf);
		ssl_error(ret);
		return NULL;
	}
#if MBEDTLS_VERSION_MAJOR < 4
	mbedtls_ssl_conf_rng(conf, mbedtls_ctr_drbg_random, &ctr_drbg);
#endif
	return conf;
}

HL_PRIM void HL_NAME(conf_close)(mbedtls_ssl_config *conf) {
	mbedtls_ssl_config_free(conf);
}

HL_PRIM void HL_NAME(conf_set_ca)(mbedtls_ssl_config *conf, hl_ssl_cert *cert) {
	mbedtls_ssl_conf_ca_chain(conf, cert->c, NULL);
}

HL_PRIM void HL_NAME(conf_set_verify)(mbedtls_ssl_config *conf, int mode) {
#ifdef HL_IOS
	// Required: checked in ssl_handshake, with the system's trust store (see ios_verify_marker).
	mbedtls_ssl_conf_verify(conf, mode == 1 ? ios_verify_marker : NULL, NULL);
	if (mode == 1) {
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
		return;
	}
#endif
	if (mode == 2)
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
	else if (mode == 1)
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_REQUIRED);
	else
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_NONE);
}

HL_PRIM void HL_NAME(conf_set_cert)(mbedtls_ssl_config *conf, hl_ssl_cert *cert, hl_ssl_pkey *key) {
	int r;
	if ((r = mbedtls_ssl_conf_own_cert(conf, cert->c, key->k)) != 0)
		ssl_error(r);
}

typedef struct {
	hl_type *t;
	hl_ssl_cert *cert;
	hl_ssl_pkey *key;
} sni_callb_ret;

static int sni_callback(void *arg, mbedtls_ssl_context *ctx, const unsigned char *name, size_t len) {
	if (name && arg) {
		vclosure *c = (vclosure*)arg;
		sni_callb_ret *ret;
		if( c->hasValue )
			ret = ((sni_callb_ret*(*)(void*, vbyte*))c->fun)(c->value, (vbyte*)name);
		else
			ret = ((sni_callb_ret*(*)(vbyte*))c->fun)((vbyte*)name);
		if (ret && ret->cert && ret->key) {
			return mbedtls_ssl_set_hs_own_cert(ctx, ret->cert->c, ret->key->k);
		}
	}
	return -1;
}

HL_PRIM void HL_NAME(conf_set_servername_callback)(mbedtls_ssl_config *conf, vclosure *cb) {
	mbedtls_ssl_conf_sni(conf, sni_callback, (void *)cb);
}


DEFINE_PRIM(TCONF, conf_new, _BOOL);
DEFINE_PRIM(_VOID, conf_close, TCONF);
DEFINE_PRIM(_VOID, conf_set_ca, TCONF TCERT);
DEFINE_PRIM(_VOID, conf_set_verify, TCONF _I32);
DEFINE_PRIM(_VOID, conf_set_cert, TCONF TCERT TPKEY);
DEFINE_PRIM(_VOID, conf_set_servername_callback, TCONF _FUN(_OBJ(TCERT TPKEY), _BYTES));

HL_PRIM hl_ssl_cert *HL_NAME(cert_load_file)(vbyte *file) {
#ifdef HL_CONSOLE
	return NULL;
#else
	int r;
	hl_ssl_cert *cert;
	mbedtls_x509_crt *x = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
	mbedtls_x509_crt_init(x);
	if ((r = mbedtls_x509_crt_parse_file(x, (char*)file)) != 0) {
		mbedtls_x509_crt_free(x);
		free(x);
		ssl_error(r);
		return NULL;
	}
	cert = (hl_ssl_cert*)hl_gc_alloc_finalizer(sizeof(hl_ssl_cert));
	cert->c = x;
	cert->finalize = cert_finalize;
	return cert;
#endif
}

HL_PRIM hl_ssl_cert *HL_NAME(cert_load_path)(vbyte *path) {
#ifdef HL_CONSOLE
	return NULL;
#else
	int r;
	hl_ssl_cert *cert;
	mbedtls_x509_crt *x = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
	mbedtls_x509_crt_init(x);
	if ((r = mbedtls_x509_crt_parse_path(x, (char*)path)) != 0) {
		mbedtls_x509_crt_free(x);
		free(x);
		ssl_error(r);
		return NULL;
	}
	cert = (hl_ssl_cert*)hl_gc_alloc_finalizer(sizeof(hl_ssl_cert));
	cert->c = x;
	cert->finalize = cert_finalize;
	return cert;
#endif
}

HL_PRIM hl_ssl_cert *HL_NAME(cert_load_defaults)() {
	hl_ssl_cert *v = NULL;
	mbedtls_x509_crt *chain = NULL;
#if defined(HL_WIN)
	HCERTSTORE store;
	PCCERT_CONTEXT cert;
	
	if (store = CertOpenSystemStore(0, (LPCWSTR)L"Root")) {
		cert = NULL;
		while (cert = CertEnumCertificatesInStore(store, cert)) {
			if (chain == NULL) {
				chain = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
				mbedtls_x509_crt_init(chain);
			}
			mbedtls_x509_crt_parse_der(chain, (unsigned char *)cert->pbCertEncoded, cert->cbCertEncoded);
		}
		CertCloseStore(store, 0);
	}
#elif defined(HL_MAC)
	CFArrayRef certs;
	// Load keychain
	if (SecTrustCopyAnchorCertificates(&certs) != errSecSuccess)
		return NULL;

	CFIndex count = CFArrayGetCount(certs);
	for(CFIndex i = 0; i < count; i++) {
		SecCertificateRef item = (SecCertificateRef)CFArrayGetValueAtIndex(certs, i);
		CFDataRef data = SecCertificateCopyData(item);
		if(data) {
			if (chain == NULL) {
				chain = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
				mbedtls_x509_crt_init(chain);
			}
			mbedtls_x509_crt_parse_der(chain, (unsigned char *)CFDataGetBytePtr(data), CFDataGetLength(data));
			CFRelease(data);
		}
	}
	CFRelease(certs);
#elif defined(HL_CONSOLE)
	chain = hl_init_cert_chain();
#endif
	if (chain != NULL) {
		v = (hl_ssl_cert*)hl_gc_alloc_finalizer(sizeof(hl_ssl_cert));
		v->c = chain;
		v->finalize = cert_finalize;
	}
	return v;
}

static vbyte *asn1_buf_to_string(mbedtls_asn1_buf *dat) {
	unsigned int i, c;
	hl_buffer *buf = hl_alloc_buffer();
	for (i = 0; i < dat->len; i++) {
		c = dat->p[i];
		if (c < 32 || c == 127 || (c > 128 && c < 160))
			hl_buffer_char(buf, '?');
		else
			hl_buffer_char(buf, c);
	}
	return (vbyte*)hl_buffer_content(buf,NULL);
}

// The following code is adapted from `library/x509_oid.c` in MbedTLS 4.0.0
// Originally Copyright The Mbed TLS Contributors
// SPDX-License-Identifier: Apache-2.0 OR GPL-2.0-or-later

#define ADD_LEN(s) s, MBEDTLS_OID_SIZE(s)
#define OID_DESCRIPTOR(s, name, description) {ADD_LEN(s)}
#define NULL_OID_DESCRIPTOR {NULL, 0}

typedef struct {
  const char *asn1; /*!< OID ASN.1 representation       */
  size_t asn1_len;  /*!< length of asn1                 */
} mbedtls_x509_oid_descriptor_t;

typedef struct {
    mbedtls_x509_oid_descriptor_t    descriptor;
    const char          *short_name;
} oid_x520_attr_t;

static const oid_x520_attr_t oid_x520_attr_type[] = {
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_CN, "id-at-commonName", "Common Name"),
        "CN",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_COUNTRY, "id-at-countryName", "Country"),
        "C",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_LOCALITY, "id-at-locality", "Locality"),
        "L",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_STATE, "id-at-state", "State"),
        "ST",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_ORGANIZATION, "id-at-organizationName",
                       "Organization"),
        "O",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_ORG_UNIT, "id-at-organizationalUnitName",
                       "Org Unit"),
        "OU",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_PKCS9_EMAIL, "emailAddress",
                       "E-mail address"),
        "emailAddress",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_SERIAL_NUMBER, "id-at-serialNumber",
                       "Serial number"),
        "serialNumber",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_POSTAL_ADDRESS, "id-at-postalAddress",
                       "Postal address"),
        "postalAddress",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_POSTAL_CODE, "id-at-postalCode",
                       "Postal code"),
        "postalCode",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_SUR_NAME, "id-at-surName", "Surname"),
        "SN",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_GIVEN_NAME, "id-at-givenName",
                       "Given name"),
        "GN",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_INITIALS, "id-at-initials", "Initials"),
        "initials",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_GENERATION_QUALIFIER,
                       "id-at-generationQualifier", "Generation qualifier"),
        "generationQualifier",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_TITLE, "id-at-title", "Title"),
        "title",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_DN_QUALIFIER, "id-at-dnQualifier",
                       "Distinguished Name qualifier"),
        "dnQualifier",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_PSEUDONYM, "id-at-pseudonym",
                       "Pseudonym"),
        "pseudonym",
    },
#ifdef MBEDTLS_OID_UID
    {
        OID_DESCRIPTOR(MBEDTLS_OID_UID, "id-uid", "User Id"),
        "uid",
    },
#endif
    {
        OID_DESCRIPTOR(MBEDTLS_OID_DOMAIN_COMPONENT, "id-domainComponent",
                       "Domain component"),
        "DC",
    },
    {
        OID_DESCRIPTOR(MBEDTLS_OID_AT_UNIQUE_IDENTIFIER,
                       "id-at-uniqueIdentifier", "Unique Identifier"),
        "uniqueIdentifier",
    },
    {
        NULL_OID_DESCRIPTOR,
        NULL,
    }};

static const oid_x520_attr_t *
oid_x520_attr_from_asn1(const mbedtls_asn1_buf *oid) {
  const oid_x520_attr_t *p = (oid_x520_attr_type);
  const mbedtls_x509_oid_descriptor_t *cur =
      (const mbedtls_x509_oid_descriptor_t *)p;
  if (p == NULL || oid == NULL)
    return NULL;
  while (cur->asn1 != NULL) {
    if (cur->asn1_len == oid->len && memcmp(cur->asn1, oid->p, oid->len) == 0) {
      return p;
    }
    p++;
    cur = (const mbedtls_x509_oid_descriptor_t *)p;
  }
  return NULL;
}

static int oid_get_attr_short_name(const mbedtls_asn1_buf *oid,
                                         const char **short_name) {
  const oid_x520_attr_t *data = oid_x520_attr_from_asn1(oid);
  if (data == NULL)
    return -0x2100;
  *short_name = data->short_name;
  return 0;
}

// end code adapted from MbedTLS

HL_PRIM vbyte *HL_NAME(cert_get_subject)(hl_ssl_cert *cert, vbyte *objname) {
	mbedtls_x509_name *obj = &cert->c->subject;
	const char *rname = (char*)objname;
	while (obj != NULL) {
		const char *oname;
		int r = oid_get_attr_short_name(&obj->oid, &oname);
		if (r == 0 && strcmp(oname, rname) == 0)
			return asn1_buf_to_string(&obj->val);
		obj = obj->next;
	}
	return NULL;
}

HL_PRIM vbyte *HL_NAME(cert_get_issuer)(hl_ssl_cert *cert, vbyte *objname) {
	mbedtls_x509_name *obj = &cert->c->issuer;
	const char *rname = (char*)objname;
	while (obj != NULL) {
		const char *oname;
		int r = oid_get_attr_short_name(&obj->oid, &oname);
		if (r == 0 && strcmp(oname, rname) == 0)
			return asn1_buf_to_string(&obj->val);
		obj = obj->next;
	}
	return NULL;
}

HL_PRIM varray *HL_NAME(cert_get_altnames)(hl_ssl_cert *cert) {
	mbedtls_asn1_sequence *cur;
	int count = 0;
	int pos = 0;
	varray *a = NULL;
	vbyte **current = NULL;
	mbedtls_x509_crt *crt = cert->c;
#if MBEDTLS_VERSION_MAJOR >= 3
	if (mbedtls_x509_crt_has_ext_type(crt, MBEDTLS_X509_EXT_SUBJECT_ALT_NAME)) {
#else
	if (crt->ext_types & MBEDTLS_X509_EXT_SUBJECT_ALT_NAME) {
#endif
		cur = &crt->subject_alt_names;
		while (cur != NULL) {
			if (pos == count) {
				int ncount = count == 0 ? 16 : count * 2;
				varray *narr = hl_alloc_array(&hlt_bytes, ncount);
				vbyte **ncur = hl_aptr(narr, vbyte*);
				memcpy(ncur, current, count * sizeof(void*));
				current = ncur;
				a = narr;
				count = ncount;
			}
			current[pos++] = asn1_buf_to_string(&cur->buf);
			cur = cur->next;
		}
	}
	if (a == NULL) a = hl_alloc_array(&hlt_bytes, 0);
	a->size = pos;
	return a;
}

static varray *x509_time_to_array(mbedtls_x509_time *t) {
	varray *a = NULL;
	int *p;
	if (!t)
		hl_error("Invalid x509 time");
	a = hl_alloc_array(&hlt_i32, 6);
	p = hl_aptr(a, int);
	p[0] = t->year;
	p[1] = t->mon;
	p[2] = t->day;
	p[3] = t->hour;
	p[4] = t->min;
	p[5] = t->sec;
	return a;
}

HL_PRIM varray *HL_NAME(cert_get_notbefore)(hl_ssl_cert *cert) {
	return x509_time_to_array(&cert->c->valid_from);
}

HL_PRIM varray *HL_NAME(cert_get_notafter)(hl_ssl_cert *cert) {
	return x509_time_to_array(&cert->c->valid_to);
}

HL_PRIM hl_ssl_cert *HL_NAME(cert_get_next)(hl_ssl_cert *cert) {
	hl_ssl_cert *ncert;
	if (cert->c->next == NULL)
		return NULL;
	ncert = (hl_ssl_cert*)hl_gc_alloc_noptr(sizeof(hl_ssl_cert));
	ncert->c = cert->c->next;
	return ncert;
}

HL_PRIM hl_ssl_cert *HL_NAME(cert_add_pem)(hl_ssl_cert *cert, vbyte *data) {
	mbedtls_x509_crt *crt;
	int r, len;
	unsigned char *buf;
	if (cert != NULL)
		crt = cert->c;
	else{
		crt = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
		mbedtls_x509_crt_init(crt);
	}
	len = (int)strlen((char*)data) + 1;
	buf = (unsigned char *)malloc(len);
	memcpy(buf, (char*)data, len - 1);
	buf[len - 1] = '\0';
	r = mbedtls_x509_crt_parse(crt, buf, len);
	free(buf);
	if (r < 0) {
		if (cert == NULL) {
			mbedtls_x509_crt_free(crt);
			free(crt);
		}
		ssl_error(r);
		return NULL;
	}
	if (cert == NULL) {
		cert = (hl_ssl_cert*)hl_gc_alloc_finalizer(sizeof(hl_ssl_cert));
		cert->c = crt;
		cert->finalize = cert_finalize;
	}
	return cert;
}

HL_PRIM hl_ssl_cert *HL_NAME(cert_add_der)(hl_ssl_cert *cert, vbyte *data, int len) {
	mbedtls_x509_crt *crt;
	int r;
	if (cert != NULL)
		crt = cert->c;
	else {
		crt = (mbedtls_x509_crt*)malloc(sizeof(mbedtls_x509_crt));
		mbedtls_x509_crt_init(crt);
	}
	if ((r = mbedtls_x509_crt_parse_der(crt, (const unsigned char*)data, len)) < 0) {
		if (cert == NULL) {
			mbedtls_x509_crt_free(crt);
			free(crt);
		}
		ssl_error(r);
		return NULL;
	}
	if (cert == NULL) {
		cert = (hl_ssl_cert*)hl_gc_alloc_finalizer(sizeof(hl_ssl_cert));
		cert->c = crt;
		cert->finalize = cert_finalize;
	}
	return cert;
}


DEFINE_PRIM(TCERT, cert_load_defaults, _NO_ARG);
DEFINE_PRIM(TCERT, cert_load_file, _BYTES);
DEFINE_PRIM(TCERT, cert_load_path, _BYTES);
DEFINE_PRIM(_BYTES, cert_get_subject, TCERT _BYTES);
DEFINE_PRIM(_BYTES, cert_get_issuer, TCERT _BYTES);
DEFINE_PRIM(_ARR, cert_get_altnames, TCERT);
DEFINE_PRIM(_ARR, cert_get_notbefore, TCERT);
DEFINE_PRIM(_ARR, cert_get_notafter, TCERT);
DEFINE_PRIM(TCERT, cert_get_next, TCERT);
DEFINE_PRIM(TCERT, cert_add_pem, TCERT _BYTES);
DEFINE_PRIM(TCERT, cert_add_der, TCERT _BYTES _I32);


HL_PRIM hl_ssl_pkey *HL_NAME(key_from_der)(vbyte *data, int len, bool pub) {
	int r;
	hl_ssl_pkey *key;
	mbedtls_pk_context *pk = (mbedtls_pk_context *)malloc(sizeof(mbedtls_pk_context));
	mbedtls_pk_init(pk);
	if (pub)
		r = mbedtls_pk_parse_public_key(pk, (const unsigned char*)data, len);
	else
#if MBEDTLS_VERSION_MAJOR >= 4
		r = mbedtls_pk_parse_key(pk, (const unsigned char*)data, len, NULL, 0);
#elif MBEDTLS_VERSION_MAJOR >= 3
		r = mbedtls_pk_parse_key(pk, (const unsigned char*)data, len, NULL, 0, mbedtls_ctr_drbg_random, &ctr_drbg);
#else
		r = mbedtls_pk_parse_key(pk, (const unsigned char*)data, len, NULL, 0);
#endif
	if (r != 0) {
		mbedtls_pk_free(pk);
		free(pk);
		ssl_error(r);
		return NULL;
	}
	key = (hl_ssl_pkey*)hl_gc_alloc_finalizer(sizeof(hl_ssl_pkey));
	key->k = pk;
	key->finalize = pkey_finalize;
	return key;
}

HL_PRIM hl_ssl_pkey *HL_NAME(key_from_pem)(vbyte *data, bool pub, vbyte *pass) {
	int r, len;
	hl_ssl_pkey *key;
	unsigned char *buf;
	mbedtls_pk_context *pk = (mbedtls_pk_context *)malloc(sizeof(mbedtls_pk_context));
	mbedtls_pk_init(pk);
	len = (int)strlen((char*)data) + 1;
	buf = (unsigned char *)malloc(len);
	memcpy(buf, (char*)data, len - 1);
	buf[len - 1] = '\0';
	if (pub)
		r = mbedtls_pk_parse_public_key(pk, buf, len);
#if MBEDTLS_VERSION_MAJOR >= 4
	else if (pass == NULL)
		r = mbedtls_pk_parse_key(pk, buf, len, NULL, 0);
	else
		r = mbedtls_pk_parse_key(pk, buf, len, (const unsigned char*)pass, strlen((char*)pass));
#elif MBEDTLS_VERSION_MAJOR >= 3
	else if (pass == NULL)
		r = mbedtls_pk_parse_key(pk, buf, len, NULL, 0, mbedtls_ctr_drbg_random, &ctr_drbg);
	else
		r = mbedtls_pk_parse_key(pk, buf, len, (const unsigned char*)pass, strlen((char*)pass), mbedtls_ctr_drbg_random, &ctr_drbg);
#else
	else if (pass == NULL)
		r = mbedtls_pk_parse_key(pk, buf, len, NULL, 0);
	else
		r = mbedtls_pk_parse_key(pk, buf, len, (const unsigned char*)pass, strlen((char*)pass));
#endif
	free(buf);
	if (r != 0) {
		mbedtls_pk_free(pk);
		free(pk);
		ssl_error(r);
		return NULL;
	}
	key = (hl_ssl_pkey*)hl_gc_alloc_finalizer(sizeof(hl_ssl_pkey));
	key->k = pk;
	key->finalize = pkey_finalize;
	return key;
}

DEFINE_PRIM(TPKEY, key_from_der, _BYTES _I32 _BOOL);
DEFINE_PRIM(TPKEY, key_from_pem, _BYTES _BOOL _BYTES);

static mbedtls_md_type_t md_type_from_string(const char *alg) {
  if (strcmp(alg, "MD5") == 0) {
	return MBEDTLS_MD_MD5;
  } else if(strcmp(alg, "SHA1") == 0) {
	return MBEDTLS_MD_SHA1;
  } else if (strcmp(alg, "SHA224") == 0) {
    return MBEDTLS_MD_SHA224;
  } else if (strcmp(alg, "SHA256") == 0) {
    return MBEDTLS_MD_SHA256;
  } else if (strcmp(alg, "SHA384") == 0) {
    return MBEDTLS_MD_SHA384;
  } else if (strcmp(alg, "SHA512") == 0) {
    return MBEDTLS_MD_SHA512;
  } else if (strcmp(alg, "RIPEMD160") == 0) {
    return MBEDTLS_MD_RIPEMD160;
  } else {
	hl_error("Unknown hash algorithm: %s", alg);
  }
}

HL_PRIM vbyte *HL_NAME(dgst_make)(vbyte *data, int len, vbyte *alg, int *size) {
	const mbedtls_md_info_t *md;
	int mdlen, r = -1;
	vbyte *out;

	md = mbedtls_md_info_from_type(md_type_from_string((char*)alg));
	if (md == NULL) {
		hl_error("Invalid hash algorithm");
		return NULL;
	}

	mdlen = mbedtls_md_get_size(md);
	*size = mdlen;
	out = hl_gc_alloc_noptr(mdlen);
	if ((r = mbedtls_md(md, (const unsigned char *)data, len, out)) != 0){
		ssl_error(r);
		return NULL;
	}
	return out;
}

HL_PRIM vbyte *HL_NAME(dgst_sign)(vbyte *data, int len, hl_ssl_pkey *key, vbyte *alg, int *size) {
	const mbedtls_md_info_t *md;
	int r = -1;
	vbyte *out;
	unsigned char hash[MBEDTLS_MD_MAX_SIZE];
	size_t ssize = size ? *size : 0;

	md = mbedtls_md_info_from_type(md_type_from_string((char*)alg));
	if (md == NULL) {
		hl_error("Invalid hash algorithm");
		return NULL;
	}

	if ((r = mbedtls_md(md, (unsigned char *)data, len, hash)) != 0){
		ssl_error(r);
		return NULL;
	}
#if MBEDTLS_VERSION_MAJOR >= 4
	out = hl_gc_alloc_noptr(MBEDTLS_PK_SIGNATURE_MAX_SIZE);
	if ((r = mbedtls_pk_sign(key->k, mbedtls_md_get_type(md), hash, mbedtls_md_get_size(md), out, MBEDTLS_PK_SIGNATURE_MAX_SIZE, (size ? &ssize : NULL))) != 0) {
#elif MBEDTLS_VERSION_MAJOR >= 3
	out = hl_gc_alloc_noptr(MBEDTLS_PK_SIGNATURE_MAX_SIZE);
	if ((r = mbedtls_pk_sign(key->k, mbedtls_md_get_type(md), hash, mbedtls_md_get_size(md), out, MBEDTLS_PK_SIGNATURE_MAX_SIZE, (size ? &ssize : NULL), mbedtls_ctr_drbg_random, &ctr_drbg)) != 0) {
#else
	out = hl_gc_alloc_noptr(MBEDTLS_MPI_MAX_SIZE);
	if ((r = mbedtls_pk_sign(key->k, mbedtls_md_get_type(md), hash, 0, out, (size ? &ssize : NULL), mbedtls_ctr_drbg_random, &ctr_drbg)) != 0){
#endif
		ssl_error(r);
		return NULL;
	}
	if( size ) *size = (int)ssize;
	return out;
}

HL_PRIM bool HL_NAME(dgst_verify)(vbyte *data, int dlen, vbyte *sign, int slen, hl_ssl_pkey *key, vbyte *alg) {
	const mbedtls_md_info_t *md;
	int r = -1;
	unsigned char hash[MBEDTLS_MD_MAX_SIZE];
	
	md = mbedtls_md_info_from_type(md_type_from_string((char*)alg));
	if (md == NULL) {
		hl_error("Invalid hash algorithm");
		return false;
	}

	if ((r = mbedtls_md(md, (const unsigned char *)data, dlen, hash)) != 0)
		return ssl_error(r);

	if ((r = mbedtls_pk_verify(key->k, mbedtls_md_get_type(md), hash, 0, (unsigned char *)sign, slen)) != 0)
		return false;

	return true;
}

DEFINE_PRIM(_BYTES, dgst_make, _BYTES _I32 _BYTES _REF(_I32));
DEFINE_PRIM(_BYTES, dgst_sign, _BYTES _I32 TPKEY _BYTES _REF(_I32));
DEFINE_PRIM(_BOOL, dgst_verify, _BYTES _I32 _BYTES _I32 TPKEY _BYTES);


#if _MSC_VER

static void threading_mutex_init_alt(mbedtls_threading_mutex_t *mutex) {
	if (mutex == NULL)
		return;
	InitializeCriticalSection(&mutex->cs);
	mutex->is_valid = 1;
}

static void threading_mutex_free_alt(mbedtls_threading_mutex_t *mutex) {
	if (mutex == NULL || !mutex->is_valid)
		return;
	DeleteCriticalSection(&mutex->cs);
	mutex->is_valid = 0;
}

static int threading_mutex_lock_alt(mbedtls_threading_mutex_t *mutex) {
	if (mutex == NULL || !mutex->is_valid)
		return(MBEDTLS_ERR_THREADING_BAD_INPUT_DATA);

	EnterCriticalSection(&mutex->cs);
	return(0);
}

static int threading_mutex_unlock_alt(mbedtls_threading_mutex_t *mutex) {
	if (mutex == NULL || !mutex->is_valid)
		return(MBEDTLS_ERR_THREADING_BAD_INPUT_DATA);

	LeaveCriticalSection(&mutex->cs);
	return(0);
}

#endif

HL_PRIM void HL_NAME(ssl_init)() {
	if (ssl_init_done)
		return;
	ssl_init_done = true;
#if _MSC_VER
	mbedtls_threading_set_alt(threading_mutex_init_alt, threading_mutex_free_alt,
		threading_mutex_lock_alt, threading_mutex_unlock_alt);
#endif

	// Init RNG
#if MBEDTLS_VERSION_MAJOR < 4
	mbedtls_entropy_init(&entropy);
	mbedtls_ctr_drbg_init(&ctr_drbg);
	mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy, NULL, 0);
#endif
	#ifdef MBEDTLS_PSA_CRYPTO_C
	psa_crypto_init();
	#endif
}

DEFINE_PRIM(_VOID, ssl_init, _NO_ARG);

// ---------------------------------------------------------------------------
// Making an identity, rather than only reading one.
//
// Everything above this line loads keys and certificates that something else
// produced. These four make one: an RSA key, a self-signed certificate over
// it, and the raw DER of any certificate — which is what a protocol needs when
// it hashes the peer's public key rather than merely trusting it.
//
// Added for clients that must stand up their own identity on a device with no
// shell to run `openssl` in (Android). mbedtls could always do this; nothing
// had exposed it.
//
// TWO IMPLEMENTATIONS, because mbedtls 4 removed the old one. Up to 3.x a key
// is generated straight into a pk context with the library's own RNG; from 4.x
// key generation belongs to PSA and is copied back into a pk context to be
// written out. Everything after that step is common to both.
// ---------------------------------------------------------------------------

#include "mbedtls/x509_crt.h"
#include <time.h>

#if MBEDTLS_VERSION_MAJOR < 4
#include "mbedtls/rsa.h"
#endif

/** The DER this certificate was parsed from, byte for byte. mbedtls keeps it
    on the chain (`raw`), so this hands back what the peer actually sent — the
    bytes a fingerprint or a key hash has to be computed over.

    Answers null for a null certificate rather than faulting, which also makes
    it the cheapest way for a caller to ask whether these primitives exist. */
HL_PRIM vbyte *HL_NAME(cert_get_der)(hl_ssl_cert *cert, int *size) {
	vbyte *out;
	if (cert == NULL || cert->c == NULL || cert->c->raw.p == NULL) {
		*size = 0;
		return NULL;
	}
	*size = (int)cert->c->raw.len;
	out = hl_alloc_bytes(*size);
	memcpy(out, cert->c->raw.p, *size);
	return out;
}

/** A fresh RSA private key. `bits` is the modulus size (2048 is the sane
    floor); the public exponent is 65537, as every other tool picks. */
HL_PRIM hl_ssl_pkey *HL_NAME(key_generate_rsa)(int bits) {
	int r;
	hl_ssl_pkey *key;
	mbedtls_pk_context *pk;
	HL_NAME(ssl_init)();   // seeds the RNG / starts PSA, and only there
	pk = (mbedtls_pk_context *)malloc(sizeof(mbedtls_pk_context));
	mbedtls_pk_init(pk);
#if MBEDTLS_VERSION_MAJOR >= 4
	{
		psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
		mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
		psa_status_t s;
		psa_set_key_type(&attr, PSA_KEY_TYPE_RSA_KEY_PAIR);
		psa_set_key_bits(&attr, (size_t)bits);
		// EXPORT because the key has to leave PSA twice: into the pk context
		// that signs the certificate, and into the PEM written to disk.
		psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH |
			PSA_KEY_USAGE_SIGN_MESSAGE | PSA_KEY_USAGE_EXPORT);
		psa_set_key_algorithm(&attr, PSA_ALG_RSA_PKCS1V15_SIGN(PSA_ALG_SHA_256));
		s = psa_generate_key(&attr, &id);
		r = (s == PSA_SUCCESS) ? 0 : (int)s;
		if (r == 0) {
			r = mbedtls_pk_copy_from_psa(id, pk);
			psa_destroy_key(id);   // the pk context has its own copy now
		}
	}
#else
	r = mbedtls_pk_setup(pk, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
	if (r == 0)
		r = mbedtls_rsa_gen_key(mbedtls_pk_rsa(*pk), mbedtls_ctr_drbg_random,
			&ctr_drbg, (unsigned int)bits, 65537);
#endif
	if (r != 0) {
		mbedtls_pk_free(pk);
		free(pk);
		ssl_error(r);
		return NULL;
	}
	key = (hl_ssl_pkey*)hl_gc_alloc_finalizer(sizeof(hl_ssl_pkey));
	key->k = pk;
	key->finalize = pkey_finalize;
	return key;
}

/** The private key as PEM, ready to be written beside the certificate. */
HL_PRIM vbyte *HL_NAME(key_write_pem)(hl_ssl_pkey *key) {
	// Comfortably past a 4096-bit key's PEM. mbedtls writes from the END of
	// this buffer, so it must not be tight.
	unsigned char buf[16000];
	int r;
	if (key == NULL || key->k == NULL) return NULL;
	memset(buf, 0, sizeof(buf));
	r = mbedtls_pk_write_key_pem(key->k, buf, sizeof(buf));
	if (r != 0) {
		ssl_error(r);
		return NULL;
	}
	return hl_copy_bytes((vbyte*)buf, (int)strlen((char*)buf) + 1);
}

/**
 * A self-signed certificate over `key`, valid from a day ago (so a peer whose
 * clock runs slightly behind ours does not reject it as not-yet-valid) until
 * `days` from now. `cn` is the common name, and is the whole subject.
 */
HL_PRIM vbyte *HL_NAME(cert_write_self_signed)(hl_ssl_pkey *key, vbyte *cn, int days) {
	mbedtls_x509write_cert crt;
	unsigned char buf[8192];
	unsigned char serial[16];
	char subject[512];
	char from[16], to[16];
	time_t now, t0, t1;
	struct tm tm0, tm1;
	int r, i;

	if (key == NULL || key->k == NULL) return NULL;
	HL_NAME(ssl_init)();

	// A serial unlikely to repeat between two installs. Nothing here consults
	// it, but two certificates from one issuer sharing a serial is malformed.
	r = -1;
#if MBEDTLS_VERSION_MAJOR >= 4
	r = (psa_generate_random(serial, sizeof(serial)) == PSA_SUCCESS) ? 0 : -1;
#else
	r = mbedtls_ctr_drbg_random(&ctr_drbg, serial, sizeof(serial));
#endif
	if (r != 0)
		for (i = 0; i < (int)sizeof(serial); i++) serial[i] = (unsigned char)(i + 1);
	serial[0] &= 0x7F;             // a positive INTEGER
	if (serial[0] == 0) serial[0] = 1;

	snprintf(subject, sizeof(subject), "CN=%s", cn == NULL ? "client" : (char*)cn);

	now = time(NULL);
	t0 = now - 24 * 60 * 60;
	t1 = now + (time_t)days * 24 * 60 * 60;
#ifdef HL_WIN
	gmtime_s(&tm0, &t0);
	gmtime_s(&tm1, &t1);
#else
	gmtime_r(&t0, &tm0);
	gmtime_r(&t1, &tm1);
#endif
	strftime(from, sizeof(from), "%Y%m%d%H%M%S", &tm0);
	strftime(to, sizeof(to), "%Y%m%d%H%M%S", &tm1);

	mbedtls_x509write_crt_init(&crt);
	mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
	mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
	mbedtls_x509write_crt_set_subject_key(&crt, key->k);
	mbedtls_x509write_crt_set_issuer_key(&crt, key->k);   // self-signed
	r = mbedtls_x509write_crt_set_subject_name(&crt, subject);
	if (r == 0) r = mbedtls_x509write_crt_set_issuer_name(&crt, subject);
#if MBEDTLS_VERSION_NUMBER >= 0x03040000
	if (r == 0) r = mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial));
#else
	// set_serial_raw only arrived in 3.4; Linux distros still ship 2.28
	if (r == 0) {
		mbedtls_mpi sn;
		mbedtls_mpi_init(&sn);
		r = mbedtls_mpi_read_binary(&sn, serial, sizeof(serial));
		if (r == 0) r = mbedtls_x509write_crt_set_serial(&crt, &sn);
		mbedtls_mpi_free(&sn);
	}
#endif
	if (r == 0) r = mbedtls_x509write_crt_set_validity(&crt, from, to);
	if (r == 0) r = mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1);
	if (r == 0) {
		memset(buf, 0, sizeof(buf));
#if MBEDTLS_VERSION_MAJOR >= 4
		r = mbedtls_x509write_crt_pem(&crt, buf, sizeof(buf));
#else
		r = mbedtls_x509write_crt_pem(&crt, buf, sizeof(buf),
			mbedtls_ctr_drbg_random, &ctr_drbg);
#endif
	}
	mbedtls_x509write_crt_free(&crt);
	if (r != 0) {
		ssl_error(r);
		return NULL;
	}
	return hl_copy_bytes((vbyte*)buf, (int)strlen((char*)buf) + 1);
}

DEFINE_PRIM(_BYTES, cert_get_der, TCERT _REF(_I32));
DEFINE_PRIM(TPKEY, key_generate_rsa, _I32);
DEFINE_PRIM(_BYTES, key_write_pem, TPKEY);
DEFINE_PRIM(_BYTES, cert_write_self_signed, TPKEY _BYTES _I32);

// ---------------------------------------------------------------------------
// P-256 key agreement and AES-256-GCM.
//
// For clients that speak a protocol of their own over those two, as WebCrypto offers them to a
// browser. PSA only: Mbed TLS 4 removed the calls beneath it, and 3.6 has it as well.
// ---------------------------------------------------------------------------

#if defined(MBEDTLS_PSA_CRYPTO_C) && MBEDTLS_VERSION_NUMBER >= 0x03060000
#define HL_SSL_VAULT_CRYPTO
#include "mbedtls/platform_util.h"
#endif

#define P256_SCALAR 32
#define P256_POINT 65
#define GCM_KEY 32
#define GCM_NONCE 12
#define GCM_TAG 16

/** A new key pair: the private scalar (32 bytes), then the uncompressed public point (65).
    Null if the platform could not make one. */
HL_PRIM vbyte *HL_NAME(p256_generate)() {
#ifdef HL_SSL_VAULT_CRYPTO
	unsigned char buf[P256_SCALAR + P256_POINT];
	psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
	mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
	size_t n = 0, m = 0;
	vbyte *out = NULL;
	HL_NAME(ssl_init)();
	psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
	psa_set_key_bits(&attr, 256);
	psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DERIVE | PSA_KEY_USAGE_EXPORT);
	psa_set_key_algorithm(&attr, PSA_ALG_ECDH);
	if( psa_generate_key(&attr, &id) == PSA_SUCCESS ) {
		if( psa_export_key(id, buf, P256_SCALAR, &n) == PSA_SUCCESS && n == P256_SCALAR
			&& psa_export_public_key(id, buf + P256_SCALAR, P256_POINT, &m) == PSA_SUCCESS && m == P256_POINT )
			out = hl_copy_bytes((vbyte*)buf, sizeof(buf));
		psa_destroy_key(id);
	}
	mbedtls_platform_zeroize(buf, sizeof(buf));
	return out;
#else
	return NULL;
#endif
}

/** The 32-byte shared secret of a private key (PKCS8 DER) and a peer's uncompressed point (65 bytes).
    Null if the key is not a P-256 one, or the point is not on the curve. */
HL_PRIM vbyte *HL_NAME(p256_derive)(vbyte *pkcs8, int len, vbyte *peer) {
#ifdef HL_SSL_VAULT_CRYPTO
	unsigned char secret[32];
	psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
	mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
	mbedtls_pk_context pk;
	size_t n = 0;
	int r;
	vbyte *out = NULL;
	if( pkcs8 == NULL || len <= 0 || peer == NULL )
		return NULL;
	HL_NAME(ssl_init)();
	mbedtls_pk_init(&pk);
#if MBEDTLS_VERSION_MAJOR >= 4
	r = mbedtls_pk_parse_key(&pk, (const unsigned char*)pkcs8, len, NULL, 0);
#else
	r = mbedtls_pk_parse_key(&pk, (const unsigned char*)pkcs8, len, NULL, 0, mbedtls_ctr_drbg_random, &ctr_drbg);
#endif
	if( r == 0 && mbedtls_pk_get_psa_attributes(&pk, PSA_KEY_USAGE_DERIVE, &attr) == 0
		&& psa_get_key_type(&attr) == PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1)
		&& psa_get_key_bits(&attr) == 256 ) {
		psa_set_key_algorithm(&attr, PSA_ALG_ECDH);
		if( mbedtls_pk_import_into_psa(&pk, &attr, &id) == 0 ) {
			if( psa_raw_key_agreement(PSA_ALG_ECDH, id, (const uint8_t*)peer, P256_POINT, secret, sizeof(secret), &n) == PSA_SUCCESS
				&& n == sizeof(secret) )
				out = hl_copy_bytes((vbyte*)secret, sizeof(secret));
			psa_destroy_key(id);
		}
	}
	mbedtls_pk_free(&pk);
	mbedtls_platform_zeroize(secret, sizeof(secret));
	return out;
#else
	return NULL;
#endif
}

/** AES-256-GCM with a 12-byte nonce; the 16-byte tag follows the ciphertext. `out` holds len + 16
    bytes when encrypting and len - 16 when decrypting. 0 done, 1 wrong tag, -1 anything else. */
HL_PRIM int HL_NAME(aes256_gcm)(bool encrypt, vbyte *key, vbyte *nonce, vbyte *aad, int aad_len, vbyte *in, int len, vbyte *out) {
#ifdef HL_SSL_VAULT_CRYPTO
	psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
	mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
	unsigned char none[1];
	size_t n = 0, size;
	psa_status_t s;
	if( key == NULL || nonce == NULL || aad_len < 0 || len < (encrypt ? 0 : GCM_TAG) || len > 0x7FFFFFFF - GCM_TAG )
		return -1;
	size = encrypt ? (size_t)len + GCM_TAG : (size_t)len - GCM_TAG;
	HL_NAME(ssl_init)();
	psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
	psa_set_key_bits(&attr, 256);
	psa_set_key_usage_flags(&attr, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
	psa_set_key_algorithm(&attr, PSA_ALG_GCM);
	if( psa_import_key(&attr, (const uint8_t*)key, GCM_KEY, &id) != PSA_SUCCESS )
		return -1;
	if( encrypt )
		s = psa_aead_encrypt(id, PSA_ALG_GCM, (const uint8_t*)nonce, GCM_NONCE, (const uint8_t*)aad, aad_len,
			(const uint8_t*)in, len, (uint8_t*)out, size, &n);
	else
		s = psa_aead_decrypt(id, PSA_ALG_GCM, (const uint8_t*)nonce, GCM_NONCE, (const uint8_t*)aad, aad_len,
			(const uint8_t*)in, len, size == 0 ? none : (uint8_t*)out, size, &n);
	psa_destroy_key(id);
	if( s == PSA_ERROR_INVALID_SIGNATURE )
		return 1;
	return s == PSA_SUCCESS && n == size ? 0 : -1;
#else
	return -1;
#endif
}

DEFINE_PRIM(_BYTES, p256_generate, _NO_ARG);
DEFINE_PRIM(_BYTES, p256_derive, _BYTES _I32 _BYTES);
DEFINE_PRIM(_I32, aes256_gcm, _BOOL _BYTES _BYTES _BYTES _I32 _BYTES _I32 _BYTES);
