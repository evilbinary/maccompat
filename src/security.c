/*
 * security.c - shims for Security.framework symbols added in macOS 12+
 *
 *   SecTrustCopyCertificateChain  (introduced in macOS 12)
 *
 * The target's references to Security are two-level namespace bindings, so like the
 * libSystem shims they only resolve after injection with DYLD_FORCE_FLAT_NAMESPACE=1.
 * Older systems only have SecTrustGetCertificateCount / SecTrustGetCertificateAtIndex,
 * which we use to build a CFArray with the same semantics (caller owns the result and
 * must CFRelease it).
 */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

CFArrayRef compat_sec_trust_copy_cert_chain(SecTrustRef trust)
    __asm__("_SecTrustCopyCertificateChain");

CFArrayRef compat_sec_trust_copy_cert_chain(SecTrustRef trust)
{
    if (!trust) return NULL;

    CFMutableArrayRef arr = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    if (!arr) return NULL;

    CFIndex count = SecTrustGetCertificateCount(trust);
    for (CFIndex i = 0; i < count; i++) {
        SecCertificateRef cert = SecTrustGetCertificateAtIndex(trust, i);
        if (cert) CFArrayAppendValue(arr, cert);
    }
    return arr;
}
