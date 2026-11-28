// Probe: the crypto module — the merged header, the raw ciphers, and the
// container format the crypto tool relies on.
//
// WHAT THIS PROBE CHECKS
//
//   1. The merged `encrypt/crypto_win.hpp` compiles and links on its own
//      (the compat layer it absorbed must be reachable).
//   2. AES-256-CBC round trip: encrypt then decrypt gives the plaintext
//      back.
//   3. AES-256-GCM round trip: same.
//   4. A wrong key does NOT decrypt a GCM ciphertext (the auth tag
//      rejects it) — that is the whole point of an authenticated cipher.
//   5. The random salt means the same passphrase encrypts the same
//      plaintext to a DIFFERENT ciphertext every time.
//   6. The PBKDF2 stretch produces a different key for a different salt.
//   7. The hex helpers round trip.
//   8. The constant-time comparison behaves.
//   9. The CONTAINER FORMAT round trip: `EncryptToHex` then
//      `DecryptFromHex` gives the plaintext back, for both ciphers.
//  10. The container rejects a wrong passphrase, a truncated container and
//      a container whose cipher does not match the expectation.
//  11. The GENERATED key has the requested length, comes from the
//      unambiguous alphabet, and differs every time.
#include "../encrypt/crypto_format.hpp"

#include <cstdio>
#include <set>
#include <string>

using namespace utils::crypto;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what.c_str());
    if (ok) ++g_pass; else ++g_fail;
}

static bytes ToBytes(const std::string& s) {
    return bytes(s.begin(), s.end());
}

static std::string FromBytes(const bytes& b) {
    return std::string(b.begin(), b.end());
}

int main() {
    // ── 1. the header is usable on its own ───────────────────────────
    std::printf("the merged crypto header compiles and links\n");
    {
        const auto uuid = random_uuid_v4();
        check(uuid.size() == 36, "a random UUID was produced");
        check(uuid[14] == '4', "the UUID carries the version-4 marker");
    }

    // ── 2. the CBC round trip ────────────────────────────────────────
    std::printf("AES-256-CBC round trip\n");
    {
        const std::string plain = "the quick brown fox jumps over the lazy dog";
        const cipher_key ck = generate_cipher_key(cipher_mode::cbc);
        check(ck.key.size() == 32, "the key is 32 bytes (AES-256)");
        check(ck.iv.size() == 16, "the CBC IV is 16 bytes");

        const bytes ct = encrypt(ck, cipher_mode::cbc, ToBytes(plain));
        check(ct.size() % 16 == 0, "the ciphertext is block-aligned");
        check(ct.size() > plain.size(),
              "PKCS#7 padding made the ciphertext longer");

        const auto back = decrypt(ck, cipher_mode::cbc, ct);
        check(back.has_value(), "the ciphertext decrypted");
        check(back && FromBytes(*back) == plain,
              "the decrypted text equals the plaintext");
    }

    // ── 3. the GCM round trip ────────────────────────────────────────
    std::printf("AES-256-GCM round trip\n");
    {
        const std::string plain = "attack at dawn";
        const cipher_key ck = generate_cipher_key(cipher_mode::gcm);
        check(ck.iv.size() == 12, "the GCM nonce is 12 bytes");

        const bytes ct = encrypt(ck, cipher_mode::gcm, ToBytes(plain));
        check(ct.size() == plain.size() + 16,
              "the ciphertext carries a 16-byte auth tag");

        const auto back = decrypt(ck, cipher_mode::gcm, ct);
        check(back.has_value(), "the ciphertext decrypted");
        check(back && FromBytes(*back) == plain,
              "the decrypted text equals the plaintext");
    }

    // ── 4. a wrong key is rejected ───────────────────────────────────
    std::printf("a wrong key does not decrypt\n");
    {
        const std::string plain = "secret";
        cipher_key ck = generate_cipher_key(cipher_mode::gcm);
        const bytes ct = encrypt(ck, cipher_mode::gcm, ToBytes(plain));

        // Flip one bit of the key.
        cipher_key wrong = ck;
        wrong.key[0] ^= 0x01;
        const auto back = decrypt(wrong, cipher_mode::gcm, ct);
        check(!back.has_value(),
              "GCM rejects a ciphertext decrypted with the wrong key");

        // The same for CBC — the padding check fails on garbage.
        cipher_key cbc = generate_cipher_key(cipher_mode::cbc);
        const bytes cbcCt = encrypt(cbc, cipher_mode::cbc, ToBytes(plain));
        cipher_key cbcWrong = cbc;
        cbcWrong.key[0] ^= 0x01;
        const auto cbcBack = decrypt(cbcWrong, cipher_mode::cbc, cbcCt);
        check(!cbcBack.has_value(),
              "CBC rejects a ciphertext decrypted with the wrong key");
    }

    // ── 5. the same passphrase gives a different ciphertext ─────────
    std::printf("a fresh salt makes every ciphertext unique\n");
    {
        const std::string plain = "same input";
        const std::string pass = "correct horse battery staple";
        const bytes salt1 = random_bytes(16);
        const bytes salt2 = random_bytes(16);
        const bytes k1 = pbkdf2_sha256(pass, salt1, 1000, 32);
        const bytes k2 = pbkdf2_sha256(pass, salt2, 1000, 32);
        check(k1 != k2, "a different salt gives a different key");

        cipher_key ck1; ck1.key = k1; ck1.iv = random_bytes(16);
        cipher_key ck2; ck2.key = k2; ck2.iv = random_bytes(16);
        const bytes ct1 = encrypt(ck1, cipher_mode::cbc, ToBytes(plain));
        const bytes ct2 = encrypt(ck2, cipher_mode::cbc, ToBytes(plain));
        check(ct1 != ct2, "the same input encrypts to two different ciphertexts");
    }

    // ── 6. the key stretch ───────────────────────────────────────────
    std::printf("PBKDF2 stretches the passphrase\n");
    {
        const bytes salt = random_bytes(16);
        const bytes k = pbkdf2_sha256("pw", salt, 1000, 32);
        check(k.size() == 32, "the derived key is 32 bytes");
        const bytes again = pbkdf2_sha256("pw", salt, 1000, 32);
        check(k == again, "the derivation is deterministic");
        const bytes other = pbkdf2_sha256("pw2", salt, 1000, 32);
        check(k != other, "a different passphrase gives a different key");
    }

    // ── 7. the hex helpers ───────────────────────────────────────────
    std::printf("the hex helpers round trip\n");
    {
        const bytes data = { 0x00, 0x0f, 0xff, 0xa5, 0x5a };
        const std::string hex = to_hex(data);
        check(hex == "000fffa55a", "the hex encoding is correct");
        const auto back = from_hex(hex);
        check(back.has_value(), "the hex decoded");
        check(back && *back == data, "the hex round trip preserved the bytes");
        check(!from_hex("abc").has_value(),
              "an odd-length hex string is rejected");
        check(!from_hex("zz").has_value(),
              "a non-hex character is rejected");
    }

    // ── 8. the constant-time comparison ──────────────────────────────
    std::printf("the constant-time comparison behaves\n");
    {
        const bytes a = { 1, 2, 3 };
        const bytes b = { 1, 2, 3 };
        const bytes c = { 1, 2, 4 };
        check(constant_time_equals(a, b), "equal buffers compare equal");
        check(!constant_time_equals(a, c), "different buffers compare unequal");
        check(!constant_time_equals(a, bytes{ 1, 2 }),
              "buffers of different lengths compare unequal");
    }

    // ── 9. the container format round trip ──────────────────────────
    std::printf("the container format round trip\n");
    {
        const std::wstring pass = L"correct horse battery staple";
        const std::string plain = "attack at dawn";

        for (const SymCipher mode : { SymCipher::AesGcm, SymCipher::AesCbc }) {
            const auto hex = EncryptToHex(mode, plain, pass);
            check(hex.has_value(), "the plaintext was encrypted");
            if (!hex) continue;

            const auto back = DecryptFromHex(*hex, pass, mode);
            check(back.has_value(), "the container decrypted");
            check(back && *back == plain,
                  "the decrypted text equals the plaintext");

            // The container carries the salt and the nonce, so it is
            // longer than the ciphertext alone.
            check(hex->size() / 2 >= HeaderLength(mode),
                  "the container holds the salt and the nonce");
        }

        // The same input twice gives two different containers.
        const auto h1 = EncryptToHex(SymCipher::AesGcm, plain, pass);
        const auto h2 = EncryptToHex(SymCipher::AesGcm, plain, pass);
        check(h1 && h2 && *h1 != *h2,
              "the same plaintext encrypts to two different containers");
    }

    // ── 10. the container rejects what it should ─────────────────────
    std::printf("the container rejects bad input\n");
    {
        const std::wstring pass = L"right";
        const auto hex = EncryptToHex(SymCipher::AesGcm, "secret", pass);
        check(hex.has_value(), "the plaintext was encrypted");
        if (!hex) return 1;

        check(!DecryptFromHex(*hex, L"wrong", SymCipher::AesGcm).has_value(),
              "the wrong passphrase is rejected");
        check(!DecryptFromHex(*hex, pass, SymCipher::AesCbc).has_value(),
              "a container of the other cipher is rejected");
        check(!DecryptFromHex("not hex", pass, SymCipher::AesGcm).has_value(),
              "a non-hex string is rejected");
        check(!DecryptFromHex("", pass, SymCipher::AesGcm).has_value(),
              "an empty string is rejected");
        check(!DecryptFromHex("00", pass, SymCipher::AesGcm).has_value(),
              "a truncated container is rejected");

        // A container whose version byte is unknown is rejected — the
        // reader says so instead of mis-parsing it.
        std::string bumped = *hex;
        bumped[0] = '9';
        check(!DecryptFromHex(bumped, pass, SymCipher::AesGcm).has_value(),
              "an unknown format version is rejected");
    }

    // ── 11. the generated key ──────────────────────────────────────────
    std::printf("the generated key\n");
    {
        const std::wstring key = GenerateKey();
        check(key.size() == kDefaultKeyLength,
              "the key has the default length");

        // Every character comes from the alphabet, and the alphabet has no
        // ambiguous characters in it.
        bool allInAlphabet = true;
        for (const wchar_t c : key) {
            if (c > 127) { allInAlphabet = false; break; }
            if (std::char_traits<char>::find(kKeyAlphabet,
                                             std::char_traits<char>::length(kKeyAlphabet),
                                             (char)c) == nullptr) {
                allInAlphabet = false;
                break;
            }
        }
        check(allInAlphabet, "every character comes from the alphabet");

        // The ambiguous characters are excluded on purpose — they are the
        // ones people mistype when they read a key off a screen.
        const std::string ambiguous = "l1O0";
        bool hasAmbiguous = false;
        for (const char c : ambiguous) {
            if (key.find((wchar_t)c) != std::wstring::npos) hasAmbiguous = true;
        }
        check(!hasAmbiguous,
              "the key has no ambiguous characters (l, 1, O, 0)");

        // Two generated keys are different.
        check(GenerateKey() != key, "two generated keys are different");

        // A key of another length is honoured.
        check(GenerateKey(8).size() == 8, "a shorter key has the length asked for");
        check(GenerateKey(64).size() == 64, "a longer key has the length asked for");
        check(GenerateKey(0).empty(), "a zero-length key is empty");

        // Many generated keys must not repeat — the alphabet is 58
        // characters, so a collision across 100 keys of 32 characters is
        // not something a broken generator would produce.
        std::set<std::wstring> seen;
        for (int i = 0; i < 100; ++i) seen.insert(GenerateKey());
        check(seen.size() == 100, "100 generated keys are all different");

        // A generated key works as a key.
        const auto hex = EncryptToHex(SymCipher::AesGcm, "secret", key);
        check(hex.has_value(), "a generated key encrypts");
        const auto back = DecryptFromHex(*hex, key, SymCipher::AesGcm);
        check(back && *back == "secret", "a generated key decrypts");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
