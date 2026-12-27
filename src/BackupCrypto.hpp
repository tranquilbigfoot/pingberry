#ifndef BACKUPCRYPTO_HPP
#define BACKUPCRYPTO_HPP

#include <stddef.h>
#include <string>

// Crypto for Matrix server-side key backup. Deliberately free of Qt so it can
// be compiled and tested on a desktop machine.
//
//  - m.megolm_backup.v1.curve25519-aes-sha2 (via libolm's olm_pk_* API)
//  - m.secret_storage.v1.aes-hmac-sha2
//  - the "cryptographic key representation" used for recovery keys
//
// Raw keys are 32-byte std::strings; everything named *B64 is base64.
// Base64 output is unpadded, base64 input may be padded or not.
namespace BackupCrypto
{
    static const size_t KEY_LENGTH = 32;

    // Fill out with length bytes from the OS CSPRNG. Returns false (with out
    // empty) if that is unavailable; there is no weaker fallback.
    bool secureRandom(size_t length, std::string &out);

    // Base58 of [0x8B][0x01][32-byte key][parity], in space-separated groups of 4
    std::string encodeRecoveryKey(const std::string &key);
    // Whitespace is ignored. Returns false if the text is not a valid key.
    bool decodeRecoveryKey(const std::string &text, std::string &key);

    // Curve25519 public key (base64) for a raw private key, empty on error
    std::string publicKeyFromPrivate(const std::string &privateKey);

    // random must be 32 bytes from secureRandom()
    bool encryptSessionData(const std::string &publicKeyB64,
                            const std::string &plaintext,
                            const std::string &random,
                            std::string &ephemeralB64,
                            std::string &ciphertextB64,
                            std::string &macB64);

    bool decryptSessionData(const std::string &privateKey,
                            const std::string &ephemeralB64,
                            const std::string &ciphertextB64,
                            const std::string &macB64,
                            std::string &plaintext);

    // Decrypt a secret (e.g. "m.megolm_backup.v1") from secret storage
    bool decryptSecret(const std::string &storageKey,
                       const std::string &secretName,
                       const std::string &ivB64,
                       const std::string &ciphertextB64,
                       const std::string &macB64,
                       std::string &plaintext);

    // The other way round. random must be 16 bytes from secureRandom().
    bool encryptSecret(const std::string &storageKey,
                       const std::string &secretName,
                       const std::string &plaintext,
                       const std::string &random,
                       std::string &ivB64,
                       std::string &ciphertextB64,
                       std::string &macB64);

    // Unpadded
    std::string encodeBase64(const std::string &data);

    // Ed25519 signing with a 32-byte seed, as used for cross-signing keys.
    // Both results are base64, empty on error.
    std::string signingPublicKey(const std::string &seed);
    std::string sign(const std::string &seed, const std::string &message);

    // Lock something for storing it on this phone, and open it again. The same format as libolm's
    // "pickles", so this also works on those, of any kind. unlock() returns false if the key is
    // wrong or something was changed. lock() returns an empty text on error.
    std::string lock(const std::string &key, const std::string &plaintext);
    bool unlock(const std::string &key, const std::string &locked, std::string &plaintext);

    // Returns false on malformed input
    bool decodeBase64(const std::string &b64, std::string &out);
}

#endif
