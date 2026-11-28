// crypto_format.hpp — the ciphertext container format used by the crypto tool.
//
// A ciphertext on its own is not enough to decrypt it: the reader needs the
// key, the mode, the salt and the nonce. So the tool packs all of that
// into ONE hex string that can be pasted, mailed or stored in a file.
//
// THE LAYOUT
//
//     [ 1 byte version ][ 1 byte mode ][ 1 byte reserved ]
//     [ 16 bytes salt ][ N bytes nonce ][ ...ciphertext... ]
//
//   * version  — bumped when the layout changes. A reader that does not
//                know the version says so instead of mis-parsing.
//   * mode     — 0 = AES-256-CBC, 1 = AES-256-GCM. It says which cipher
//                produced the ciphertext, so a file can be decrypted
//                without being told out of band.
//   * reserved — a byte that is always zero for now. It is here so that
//                adding a field later does not move every offset.
//   * salt     — 16 random bytes. The passphrase is stretched with it, so
//                the same passphrase gives a different key every time.
//   * nonce    — 16 bytes for CBC, 12 for GCM.
//
// The nonce's length is implied by the mode byte, so it does not need a
// length of its own.
//
// WHY A FRESH SALT AND A FRESH NONCE
//
// Both are random per operation. That is what makes the ciphertext
// unpredictable: the same passphrase over the same plaintext produces a
// completely different ciphertext every time, and an observer cannot tell
// that two ciphertexts encrypt the same thing.
//
// The cost is that the salt and the nonce have to be CARRIED with the
// ciphertext — which is exactly what this format does.
//
// WHAT IS NOT IN HERE
//
// The passphrase itself. It is never stored and never transmitted: the
// reader has to already know it. Without it the ciphertext is
// unrecoverable — which is the point.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "crypto_win.hpp"
namespace utils::crypto {

// The symmetric ciphers the tool offers.
enum class SymCipher {
    AesCbc,
    AesGcm,
};

// The human-readable name of a cipher.
inline const wchar_t* CipherName(SymCipher c) {
    switch (c) {
        case SymCipher::AesGcm: return L"AES-256-GCM (authenticated)";
        case SymCipher::AesCbc:
        default:                  return L"AES-256-CBC (PKCS#7)";
    }
}

// The crypto module's mode for a cipher choice.
inline cipher_mode ToCipherMode(SymCipher c) {
    return c == SymCipher::AesGcm ? cipher_mode::gcm : cipher_mode::cbc;
}

// The nonce length a cipher uses.
inline std::size_t NonceLength(SymCipher c) {
    return c == SymCipher::AesGcm ? 12 : 16;
}

// ── Wide string -> UTF-8 ─────────────────────────────────────────────────
//
// The crypto module works on bytes, and the widgets hold UTF-16. UTF-8 is
// the encoding that survives a round trip through a hex dump, a file and
// a shell pipeline — which is what a ciphertext is going to be.
inline std::string ToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int need = ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(),
                                           static_cast<int>(s.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<std::size_t>(need), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                          out.data(), need, nullptr, nullptr);
    return out;
}

// UTF-8 -> wide string, for showing a decrypted result.
inline std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int need = ::MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                           static_cast<int>(s.size()),
                                           nullptr, 0);
    if (need <= 0) return {};
    std::wstring out(static_cast<std::size_t>(need), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                          out.data(), need);
    return out;
}

// ── The key ──────────────────────────────────────────────────────────────
//
// A passphrase is stretched into a 32-byte AES key with PBKDF2-HMAC-SHA256.
// The field therefore accepts a passphrase of ANY length and still
// produces a full-strength key.
inline constexpr std::uint32_t kKdfIterations = 100000;

inline bytes DeriveKey(const std::wstring& passphrase, const bytes& salt,
                        std::uint32_t iterations = kKdfIterations) {
    const std::string pwd = ToUtf8(passphrase);
    return pbkdf2_sha256(pwd, salt, iterations, 32);
}

// ── Generating a key ─────────────────────────────────────────────────────
//
// The key the user types is a PASSPHRASE, and this is what turns one into
// a passphrase a human can actually remember.
//
// The alphabet is deliberately unambiguous: no `l`, no `1`, no `O`, no
// `0`. Those four characters are the ones people mistype when they read a
// key off a screen and type it back in, and a mistyped key is a key that
// does not decrypt anything.
//
// The length is 32 characters from a 58-character alphabet — about 187
// bits of entropy, which is far more than the 128 bits an AES-256 key
// actually has. The excess is deliberate: it buys the user a few
// transcription mistakes' worth of slack only in the sense that the key
// space is large, NOT in the sense that a wrong key is accepted. A wrong
// key is still a wrong key, and GCM's auth tag rejects it.
inline constexpr const char* kKeyAlphabet =
    "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";

inline constexpr std::size_t kDefaultKeyLength = 32;

// Generate a random key from `kKeyAlphabet`.
//
// The randomness comes from `BCryptGenRandom` — the same CSPRNG the cipher
// itself uses — and the modulo is corrected for the bias, because a plain
// `raw[i] % n` over a 256-value byte and a 58-character alphabet would
// favour the first 4 characters slightly.
inline std::wstring GenerateKey(std::size_t length = kDefaultKeyLength) {
    if (length == 0) return {};

    // Draw enough bytes for the largest multiple of 256 that is >= the
    // requested count, and reject the tail that would introduce the bias.
    const std::size_t alphabetSize = std::char_traits<char>::length(kKeyAlphabet);
    const std::size_t limit = 256 - (256 % alphabetSize);   // 232 for 58

    std::wstring out;
    out.reserve(length);

    while (out.size() < length) {
        const bytes raw = random_bytes(length * 2);
        for (const std::uint8_t b : raw) {
            if (b >= limit) continue;             // biased — draw again
            out.push_back((wchar_t)(unsigned char)kKeyAlphabet[b % alphabetSize]);
            if (out.size() >= length) break;
        }
    }
    return out;
}

// ── The container format ─────────────────────────────────────────────────

inline constexpr std::uint8_t kFormatVersion = 1;
inline constexpr std::size_t  kSaltLength   = 16;

// The whole header, in bytes, for one cipher.
inline std::size_t HeaderLength(SymCipher c) {
    return 3 + kSaltLength + NonceLength(c);
}

// Encrypt `plaintext` and pack the result into a hex string.
//
// A fresh salt and a fresh nonce are drawn for EVERY call, so the same
// passphrase never produces the same ciphertext twice.
inline std::optional<std::string> EncryptToHex(SymCipher cipher,
                                                const std::string& plaintext,
                                                const std::wstring& passphrase) {
    try {
        const cipher_mode mode = ToCipherMode(cipher);

        const bytes salt  = random_bytes(kSaltLength);
        const bytes nonce = random_bytes(NonceLength(cipher));
        const bytes key   = DeriveKey(passphrase, salt);

        cipher_key ck;
        ck.key = key;
        ck.iv  = nonce;

        const bytes pt(plaintext.begin(), plaintext.end());
        const bytes ct = encrypt(ck, mode, pt);

        bytes packed;
        packed.reserve(HeaderLength(cipher) + ct.size());
        packed.push_back(kFormatVersion);
        packed.push_back(cipher == SymCipher::AesGcm ? 1 : 0);
        packed.push_back(0);            // reserved
        packed.insert(packed.end(), salt.begin(), salt.end());
        packed.insert(packed.end(), nonce.begin(), nonce.end());
        packed.insert(packed.end(), ct.begin(), ct.end());

        return to_hex(packed);
    } catch (...) {
        return std::nullopt;
    }
}

// Unpack a hex string and decrypt it.
//
// Returns nullopt when the input is not a valid ciphertext, when the
// passphrase is wrong, or when the cipher in the container is not the one
// the caller expects. In GCM mode a wrong passphrase makes the AUTH TAG
// fail — that is what an authenticated cipher is for.
inline std::optional<std::string> DecryptFromHex(const std::string& hex,
                                                  const std::wstring& passphrase,
                                                  SymCipher expected) {
    try {
        const auto packed = from_hex(hex);
        if (!packed) return std::nullopt;
        if (packed->size() < HeaderLength(expected)) return std::nullopt;
        if ((*packed)[0] != kFormatVersion) return std::nullopt;

        const auto cipher = ((*packed)[1] == 1) ? SymCipher::AesGcm : SymCipher::AesCbc;
        if (cipher != expected) return std::nullopt;
        if (packed->size() < HeaderLength(cipher)) return std::nullopt;

        const std::size_t saltLen  = kSaltLength;
        const std::size_t nonceLen = NonceLength(cipher);

        bytes salt(packed->begin() + 3, packed->begin() + 3 + saltLen);
        bytes nonce(packed->begin() + 3 + saltLen,
                    packed->begin() + 3 + saltLen + nonceLen);
        bytes ct(packed->begin() + 3 + saltLen + nonceLen, packed->end());

        const bytes key = DeriveKey(passphrase, salt);

        cipher_key ck;
        ck.key = key;
        ck.iv  = nonce;

        const auto plain = decrypt(ck, ToCipherMode(cipher), ct);
        if (!plain) return std::nullopt;
        return std::string(plain->begin(), plain->end());
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace utils::crypto
