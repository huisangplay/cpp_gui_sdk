// crypto_win.hpp — Windows CNG/BCrypt 加密模块（header-only）
//
// 全部基于 BCrypt（bcrypt.h）：
//   - 取代已弃用的 CryptoAPI（CryptAcquireContext 等）
//   - Win Vista 起系统自带，无需额外 DLL
//
// 提供能力：
//   1. 随机数（BCryptGenRandom，取代 rand()）
//   2. 哈希（SHA-256/384/512、SHA-1 兼容、HMAC）
//   3. 对称加密（AES-256-CBC / AES-256-GCM）
//   4. 非对称（RSA 签名/验签、RSA-OAEP 加解密）
//   5. 密钥派生（PBKDF2）
//   6. 密钥存储（DPAPI，机器/用户级）
//
// 所有接口失败时返回 std::optional / 抛 std::system_error，不静默吞错。
//
// Header-only：所有函数均为 inline，可直接 #include 使用。
//
// 原来的 bcrypt_compat.hpp 已合并进本文件 —— 它只有一个用户，
// 拆成两个文件只会让 include 路径多一个可以去掉的坑。
// 使用方需自行链接：bcrypt（BCrypt）、crypt32（DPAPI）、ole32（CoTaskMemFree）
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <bcrypt.h>
#include <dpapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>


namespace utils::crypto {

// ------------------------------------------------------------------
// 编译器兼容层（原本是独立的 bcrypt_compat.hpp）
//
// MSVC 与 MinGW-w64 的 <bcrypt.h> 声明存在差异：
//
//   BCryptGetProperty
//     MSVC : (h, prop, pbOut, cbOut, pbResult, cbResult, dwFlags)   7 参数
//     MinGW: (h, prop, pbOut, cbOut, pcbResult, dwFlags)            6 参数
//     真实 DLL 导出的是 6 参数版本（MinGW 正确）。
//
//   BCryptExportKey
//     MSVC : (hKey, hExpKey, type, pbOut, cbOut, pbResult, cbResult, dwFlags) 8 参数
//     MinGW: (hKey, hExpKey, type, pbOut, cbOut, pcbResult, dwFlags)           7 参数
//
//   BCryptCloseAlgorithmProvider
//     MSVC : (h)         MinGW: (h, flags)
//
// 这里统一封装，按编译器走对应签名，避免混用导致参数错位。
// ------------------------------------------------------------------
namespace bcapi {

// 读取 ULONG 属性；失败返回 0
inline ULONG get_ulong(BCRYPT_HANDLE obj, LPCWSTR name) {
    ULONG cb_result = 0;
    ULONG value = 0;
#if defined(__MINGW32__)
    NTSTATUS st = ::BCryptGetProperty(obj, name, reinterpret_cast<PUCHAR>(&value),
                                      sizeof(value), &cb_result, 0);
#else
    NTSTATUS st = ::BCryptGetProperty(obj, name, reinterpret_cast<PUCHAR>(&value),
                                      sizeof(value), reinterpret_cast<PUCHAR>(&cb_result),
                                      sizeof(cb_result), 0);
#endif
    if (st < 0) return 0;
    return value;
}

// 设置字符串属性（如 BCRYPT_CHAINING_MODE）
inline bool set_string(BCRYPT_ALG_HANDLE alg, LPCWSTR name, LPCWSTR value) {
    const ULONG len = static_cast<ULONG>((wcslen(value) + 1) * sizeof(wchar_t));
#if defined(__MINGW32__)
    NTSTATUS st = ::BCryptSetProperty(alg, name,
                                      reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(value)),
                                      len, 0);
#else
    NTSTATUS st = ::BCryptSetProperty(alg, name,
                                      reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(value)),
                                      len, 0);
#endif
    return st >= 0;
}

// 关闭算法提供程序
inline NTSTATUS close_alg(BCRYPT_ALG_HANDLE h) {
#if defined(__MINGW32__)
    return ::BCryptCloseAlgorithmProvider(h, 0);
#else
    return ::BCryptCloseAlgorithmProvider(h);
#endif
}

// 导出密钥 blob
// out == nullptr 时仅查询所需长度（写入 *result_size）
//
// 说明：真实 DLL 的 BCryptExportKey 是 7 参数：
//   (hKey, hExpKey, type, pbOut, cbOut, pcbResult, flags)
// 与 MinGW 头文件一致；MSVC 头文件多一个 pbResult/cbResult 拆分参数。
// 这里统一按 7 参数（真实 ABI）调用。
inline NTSTATUS export_key(BCRYPT_KEY_HANDLE key, BCRYPT_KEY_HANDLE export_key,
                            LPCWSTR blob_type, std::uint8_t* out, ULONG out_size,
                            ULONG* result_size) {
#if defined(__MINGW32__)
    return ::BCryptExportKey(key, export_key, blob_type, out, out_size,
                             result_size, 0);
#else
    return ::BCryptExportKey(key, export_key, blob_type, out, out_size,
                             nullptr, result_size, 0);
#endif
}

}
using bytes = std::vector<std::uint8_t>;

// ------------------------------------------------------------------
// 算法 / 模式枚举（需先于 detail 命名空间声明）
// ------------------------------------------------------------------

enum class hash_alg {
    sha1,     // 兼容用，不建议用于新协议
    sha256,
    sha384,
    sha512,
    md5       // 仅用于非安全场景的兼容
};

enum class cipher_mode {
    cbc,   // 带 IV，PKCS#7 padding
    gcm    // 带 IV + 12 字节 auth tag，认证加密
};

// ------------------------------------------------------------------
// 错误处理
// ------------------------------------------------------------------

// 把 NTSTATUS 转成可读消息（通过 FormatMessage）
inline std::string ntstatus_message(NTSTATUS status) {
    LPWSTR buf = nullptr;
    const DWORD len = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(status), 0,
        reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    if (len == 0 || buf == nullptr) {
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "NTSTATUS 0x%08lX",
                       static_cast<unsigned long>(status));
        return tmp;
    }
    std::wstring w(buf, len);
    ::LocalFree(buf);
    while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n' || w.back() == L' ')) w.pop_back();

    if (w.empty()) return {};
    const int need = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                            nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<std::size_t>(need), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                          out.data(), need, nullptr, nullptr);
    return out;
}

// BCrypt 系列调用失败时抛出 std::system_error
[[noreturn]] inline void throw_ntstatus(NTSTATUS status, std::string_view what) {
    throw std::system_error(static_cast<int>(status), std::system_category(),
                            std::string(what) + ": " + ntstatus_message(status));
}

// RAII：自动关闭 BCrypt 句柄
//
// 注意：MSVC 与 MinGW 的 BCryptCloseAlgorithmProvider 签名不同
//   MSVC:  NTSTATUS Close(BCRYPT_ALG_HANDLE)
//   MinGW: NTSTATUS Close(BCRYPT_ALG_HANDLE, ULONG flags)
// 因此这里用一个函数指针作为 closer，屏蔽差异。
template <typename T, typename Closer>
class bc_handle {
public:
    bc_handle() = default;
    explicit bc_handle(T h, Closer closer = Closer{}) : h_(h), closer_(closer) {}
    ~bc_handle() { reset(); }

    bc_handle(const bc_handle&) = delete;
    bc_handle& operator=(const bc_handle&) = delete;

    bc_handle(bc_handle&& other) noexcept
        : h_(other.h_), closer_(other.closer_) {
        other.h_ = 0;
    }
    bc_handle& operator=(bc_handle&& other) noexcept {
        if (this != &other) {
            reset();
            h_ = other.h_;
            closer_ = other.closer_;
            other.h_ = 0;
        }
        return *this;
    }

    void reset(T h = 0) {
        if (h_ && closer_) closer_(h_);
        h_ = h;
    }

    T get() const { return h_; }
    T release() { T t = h_; h_ = 0; return t; }
    explicit operator bool() const { return h_ != 0; }
    T* put() { reset(); return &h_; }

private:
    T h_ = 0;
    Closer closer_{};
};

inline NTSTATUS close_alg(BCRYPT_ALG_HANDLE h) {
    return bcapi::close_alg(h);
}

inline NTSTATUS close_key(BCRYPT_KEY_HANDLE h) { return ::BCryptDestroyKey(h); }
inline NTSTATUS close_hash(BCRYPT_HASH_HANDLE h) { return ::BCryptDestroyHash(h); }

using algo_handle = bc_handle<BCRYPT_ALG_HANDLE, decltype(&close_alg)>;
using key_handle  = bc_handle<BCRYPT_KEY_HANDLE,  decltype(&close_key)>;
using hash_handle = bc_handle<BCRYPT_HASH_HANDLE, decltype(&close_hash)>;


// ------------------------------------------------------------------
// 内部实现
// ------------------------------------------------------------------
namespace detail {

inline constexpr DWORD kChunk = 1u << 20;   // 1MB 分块，处理大数据

// 打开算法提供程序
inline algo_handle open_alg(LPCWSTR alg_id, LPCWSTR implementation = nullptr, ULONG flags = 0) {
    BCRYPT_ALG_HANDLE h = nullptr;
    NTSTATUS st = ::BCryptOpenAlgorithmProvider(&h, alg_id, implementation, flags);
    if (st < 0) throw_ntstatus(st, "BCryptOpenAlgorithmProvider");
    return algo_handle(h);
}

inline const wchar_t* hash_alg_name(hash_alg alg) {
    switch (alg) {
        case hash_alg::sha1:   return BCRYPT_SHA1_ALGORITHM;
        case hash_alg::sha256: return BCRYPT_SHA256_ALGORITHM;
        case hash_alg::sha384: return BCRYPT_SHA384_ALGORITHM;
        case hash_alg::sha512: return BCRYPT_SHA512_ALGORITHM;
        case hash_alg::md5:    return BCRYPT_MD5_ALGORITHM;
    }
    return BCRYPT_SHA256_ALGORITHM;
}

inline const wchar_t* cipher_chain_mode(cipher_mode mode) {
    return mode == cipher_mode::gcm ? BCRYPT_CHAIN_MODE_GCM : BCRYPT_CHAIN_MODE_CBC;
}

// 读取 ULONG 属性（走兼容层，规避 MSVC / MinGW 头文件声明差异）
inline ULONG get_prop(BCRYPT_HANDLE obj, LPCWSTR name) {
    const ULONG v = bcapi::get_ulong(obj, name);
    if (v == 0) throw_ntstatus(static_cast<NTSTATUS>(0xC000000D),
                                "BCryptGetProperty failed");
    return v;
}

// 生成 key object buffer
inline bytes make_key_object(BCRYPT_ALG_HANDLE alg) {
    const ULONG obj_len = bcapi::get_ulong(alg, BCRYPT_OBJECT_LENGTH);
    if (obj_len == 0) throw_ntstatus(static_cast<NTSTATUS>(0xC000000D),
                                     "BCryptGetProperty(OBJECT_LENGTH)");
    return bytes(obj_len);
}

// DPAPI 辅助
inline std::optional<bytes> dpapi_impl(const DATA_BLOB* in, const DATA_BLOB* entropy,
                                        const wchar_t* descr, DWORD flags, bool protect) {
    DATA_BLOB out{};
    BOOL ok = FALSE;

    if (protect) {
        ok = ::CryptProtectData(const_cast<DATA_BLOB*>(in), descr,
                                 const_cast<DATA_BLOB*>(entropy), nullptr, nullptr,
                                 flags, &out);
    } else {
        ok = ::CryptUnprotectData(const_cast<DATA_BLOB*>(in), nullptr,
                                  const_cast<DATA_BLOB*>(entropy), nullptr, nullptr,
                                  flags, &out);
    }
    if (!ok) return std::nullopt;

    bytes result(static_cast<std::size_t>(out.cbData));
    if (out.cbData > 0) {
        std::memcpy(result.data(), out.pbData, out.cbData);
    }
    ::SecureZeroMemory(out.pbData, out.cbData);
    ::LocalFree(out.pbData);
    return result;
}

inline DATA_BLOB make_blob(std::span<const std::uint8_t> data) {
    DATA_BLOB b{};
    b.pbData = reinterpret_cast<BYTE*>(const_cast<std::uint8_t*>(data.data()));
    b.cbData = static_cast<DWORD>(data.size());
    return b;
}

} // namespace detail

// ------------------------------------------------------------------
// 随机数
// ------------------------------------------------------------------

// 加密安全随机字节（失败抛异常）
inline bytes random_bytes(std::size_t count) {
    bytes out(count);
    if (count == 0) return out;

    // 注意：BCRYPT_USE_SYSTEM_PREFERRED_RNG 作为 open flag 在部分系统上
    // 会返回 STATUS_INVALID_PARAMETER，最稳妥的用法是 flags 传 0。
    auto alg = detail::open_alg(BCRYPT_RNG_ALGORITHM);
    NTSTATUS st = ::BCryptGenRandom(alg.get(), out.data(),
                                    static_cast<ULONG>(count), 0);
    if (st < 0) throw_ntstatus(st, "BCryptGenRandom");
    return out;
}

// 非抛出版本
inline std::optional<bytes> random_bytes_nothrow(std::size_t count) {
    try {
        return random_bytes(count);
    } catch (...) {
        return std::nullopt;
    }
}

// 指定字符集的随机字符串
inline std::string random_string(std::size_t length, std::string_view charset) {
    if (charset.empty()) return {};
    const auto raw = random_bytes(length);
    std::string out;
    out.reserve(length);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        out.push_back(charset[raw[i] % charset.size()]);
    }
    return out;
}

// 随机字符串，字符集为 [A-Za-z0-9]，适合生成 token / salt
inline std::string random_alnum(std::size_t length) {
    return random_string(length, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
}

// 随机 UUID v4（用 BCryptGenRandom）
inline std::string random_uuid_v4() {
    auto b = random_bytes(16);
    // version 4 + variant 位
    b[6] = static_cast<std::uint8_t>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<std::uint8_t>((b[8] & 0x3F) | 0x80);

    char buf[40];
    std::snprintf(buf, sizeof(buf),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                  b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return buf;
}

// ------------------------------------------------------------------
// 哈希
// ------------------------------------------------------------------

// HMAC：传 key 即为带密钥的哈希
inline bytes hash(hash_alg alg, std::span<const std::uint8_t> data,
                   std::span<const std::uint8_t> key) {
    // HMAC 必须用 BCRYPT_ALG_HANDLE_HMAC_FLAG 打开算法提供程序
    const bool is_hmac = !key.empty();
    auto algo = detail::open_alg(detail::hash_alg_name(alg), nullptr,
                                 is_hmac ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0);

    bytes obj = detail::make_key_object(algo.get());
    BCRYPT_HASH_HANDLE h = nullptr;
    NTSTATUS st = ::BCryptCreateHash(
        algo.get(), &h, obj.data(), static_cast<ULONG>(obj.size()),
        is_hmac ? const_cast<PUCHAR>(key.data()) : nullptr,
        is_hmac ? static_cast<ULONG>(key.size()) : 0, 0);
    if (st < 0) throw_ntstatus(st, is_hmac ? "BCryptCreateHash(HMAC)" : "BCryptCreateHash");
    hash_handle hh(h);

    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto len = static_cast<ULONG>(
            std::min<std::size_t>(detail::kChunk, data.size() - offset));
        st = ::BCryptHashData(hh.get(), const_cast<PUCHAR>(data.data() + offset), len, 0);
        if (st < 0) throw_ntstatus(st, "BCryptHashData");
        offset += len;
    }

    const ULONG result = detail::get_prop(hh.get(), BCRYPT_HASH_LENGTH);
    bytes out(result);
    st = ::BCryptFinishHash(hh.get(), out.data(), static_cast<ULONG>(out.size()), 0);
    if (st < 0) throw_ntstatus(st, "BCryptFinishHash");
    return out;
}

inline bytes hash(hash_alg alg, std::span<const std::uint8_t> data) {
    return hash(alg, data, std::span<const std::uint8_t>{});
}

inline bytes hash(hash_alg alg, std::string_view data) {
    return hash(alg, std::span<const std::uint8_t>(
                          reinterpret_cast<const std::uint8_t*>(data.data()), data.size()));
}

inline bytes hash(hash_alg alg, std::string_view data, std::span<const std::uint8_t> key) {
    return hash(alg,
                std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(data.data()), data.size()),
                key);
}

// 十六进制输出
inline std::string to_hex(std::span<const std::uint8_t> data) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (const auto b : data) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

inline std::optional<bytes> from_hex(std::string_view hex) {
    if (hex.size() % 2 != 0) return std::nullopt;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    bytes out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = nibble(hex[i]), lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return out;
}

// 常量时间比较（防时序攻击）
inline bool constant_time_equals(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) {
    if (a.size() != b.size()) return false;
    std::uint8_t diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) diff |= (a[i] ^ b[i]);
    return diff == 0;
}

// ------------------------------------------------------------------
// 对称加密
// ------------------------------------------------------------------

struct cipher_key {
    bytes key;   // 32 字节（AES-256）
    bytes iv;    // CBC: 16 字节；GCM: 12 字节
};

// 生成随机密钥与 IV
inline cipher_key generate_cipher_key(cipher_mode mode) {
    cipher_key ck;
    ck.key = random_bytes(32);   // AES-256
    ck.iv  = random_bytes(mode == cipher_mode::gcm ? 12 : 16);
    return ck;
}

// 加密。返回 ciphertext（GCM 模式下末尾附带 16 字节 auth tag）
inline bytes encrypt(const cipher_key& ck, cipher_mode mode,
                     std::span<const std::uint8_t> plaintext) {
    auto algo = detail::open_alg(BCRYPT_AES_ALGORITHM);
    if (!bcapi::set_string(algo.get(), BCRYPT_CHAINING_MODE,
                           detail::cipher_chain_mode(mode))) {
        throw_ntstatus(static_cast<NTSTATUS>(0xC000000D),
                       "BCryptSetProperty(CHAINING_MODE)");
    }

    bytes obj = detail::make_key_object(algo.get());
    BCRYPT_KEY_HANDLE kh = nullptr;
    NTSTATUS st = ::BCryptGenerateSymmetricKey(algo.get(), &kh, obj.data(),
                                               static_cast<ULONG>(obj.size()),
                                               const_cast<PUCHAR>(ck.key.data()),
                                               static_cast<ULONG>(ck.key.size()), 0);
    if (st < 0) throw_ntstatus(st, "BCryptGenerateSymmetricKey");
    key_handle kh_h(kh);

    bytes iv = ck.iv;
    bytes tag;
    if (mode == cipher_mode::gcm) {
        // 注意：BCRYPT_AUTH_TAG_LENGTH 属性在 Windows 上不可读（STATUS_NOT_SUPPORTED），
        // GCM 的标准认证标签长度固定为 16 字节，直接使用。
        constexpr std::size_t kTagLen = 16;
        tag.assign(kTagLen, 0);
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth{};
    auth.cbSize = sizeof(auth);
    // MinGW 的结构体多了 dwInfoVersion 字段，必须显式设置，否则 GCM 会失败
    auth.dwInfoVersion = BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO_VERSION;
    auth.pbNonce = iv.data();
    auth.cbNonce = static_cast<ULONG>(iv.size());
    auth.pbAuthData = nullptr;
    auth.cbAuthData = 0;
    auth.pbTag = tag.data();
    auth.cbTag = static_cast<ULONG>(tag.size());
    auth.pbMacContext = nullptr;
    auth.cbMacContext = 0;
    auth.dwFlags = 0;

    const PUCHAR pb_input = const_cast<PUCHAR>(plaintext.data());
    const ULONG cb_input = static_cast<ULONG>(plaintext.size());
    ULONG cb_result = 0;
    bytes out;

    if (mode == cipher_mode::cbc) {
        // BCryptEncrypt 要求输入长度是块大小的整数倍（CBC/ECB 必须自己做 PKCS#7 padding）
        constexpr std::size_t kBlock = 16;
        bytes padded;
        if (plaintext.empty()) {
            padded.assign(kBlock, kBlock);   // 空数据也要补一整块
        } else {
            padded.assign(plaintext.begin(), plaintext.end());
            const std::size_t rem = padded.size() % kBlock;
            const std::size_t pad = (rem == 0) ? kBlock : (kBlock - rem);
            padded.insert(padded.end(), pad, static_cast<std::uint8_t>(pad));
        }

        out.resize(padded.size());
        st = ::BCryptEncrypt(kh_h.get(), padded.data(), static_cast<ULONG>(padded.size()),
                             nullptr, iv.data(), static_cast<ULONG>(iv.size()),
                             out.data(), static_cast<ULONG>(out.size()), &cb_result, 0);
        if (st < 0) throw_ntstatus(st, "BCryptEncrypt");
        out.resize(cb_result);
        return out;
    }

    // GCM：先查长度，再实际加密
    //
    // 注意：size-query 调用会用 tag 缓冲填充认证标签并返回状态，
    // 因此正式加密必须用一个全新的 auth 结构（tag 缓冲重新置零），
    // 否则会因为 tag 缓冲已被占用而失败。
    {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO probe = auth;
        st = ::BCryptEncrypt(kh_h.get(), pb_input, cb_input, &probe, iv.data(),
                             static_cast<ULONG>(iv.size()), nullptr, 0, &cb_result, 0);
        if (st < 0) throw_ntstatus(st, "BCryptEncrypt(GCM size)");
    }

    out.resize(cb_result);
    std::fill(tag.begin(), tag.end(), 0);
    st = ::BCryptEncrypt(kh_h.get(), pb_input, cb_input, &auth, iv.data(),
                         static_cast<ULONG>(iv.size()), out.data(),
                         static_cast<ULONG>(out.size()), &cb_result, 0);
    if (st < 0) throw_ntstatus(st, "BCryptEncrypt(GCM)");
    out.resize(cb_result);
    out.insert(out.end(), tag.begin(), tag.end());   // tag 附加在末尾
    return out;
}

// 解密
inline std::optional<bytes> decrypt(const cipher_key& ck, cipher_mode mode,
                                    std::span<const std::uint8_t> ciphertext) {
    try {
        auto algo = detail::open_alg(BCRYPT_AES_ALGORITHM);
        if (!bcapi::set_string(algo.get(), BCRYPT_CHAINING_MODE,
                               detail::cipher_chain_mode(mode))) {
            return std::nullopt;
        }

        bytes obj = detail::make_key_object(algo.get());
        BCRYPT_KEY_HANDLE kh = nullptr;
        NTSTATUS st = ::BCryptGenerateSymmetricKey(algo.get(), &kh, obj.data(),
                                                   static_cast<ULONG>(obj.size()),
                                                   const_cast<PUCHAR>(ck.key.data()),
                                                   static_cast<ULONG>(ck.key.size()), 0);
        if (st < 0) return std::nullopt;
        key_handle kh_h(kh);

        bytes iv = ck.iv;
        bytes tag;
        bytes ct(ciphertext.begin(), ciphertext.end());

        if (mode == cipher_mode::gcm) {
            if (ct.size() < 16) return std::nullopt;
            tag.assign(ct.end() - 16, ct.end());
            ct.resize(ct.size() - 16);
        }

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth{};
        auth.cbSize = sizeof(auth);
        auth.dwInfoVersion = BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO_VERSION;
        auth.pbNonce = iv.data();
        auth.cbNonce = static_cast<ULONG>(iv.size());
        auth.pbTag = tag.data();
        auth.cbTag = static_cast<ULONG>(tag.size());

        const PUCHAR pb_input = const_cast<PUCHAR>(ct.data());
        const ULONG cb_input = static_cast<ULONG>(ct.size());
        ULONG cb_result = 0;
        bytes out;

        if (mode == cipher_mode::cbc) {
            if (ct.empty() || (ct.size() % 16) != 0) return std::nullopt;

            out.resize(ct.size());
            st = ::BCryptDecrypt(kh_h.get(), pb_input, cb_input, nullptr,
                                 iv.data(), static_cast<ULONG>(iv.size()),
                                 out.data(), static_cast<ULONG>(out.size()), &cb_result, 0);
            if (st < 0) return std::nullopt;
            out.resize(cb_result);

            // 去除 PKCS#7 padding
            if (out.empty()) return out;
            const std::uint8_t pad = out.back();
            if (pad == 0 || pad > 16 || pad > out.size()) return std::nullopt;
            for (std::size_t i = out.size() - pad; i < out.size(); ++i) {
                if (out[i] != pad) return std::nullopt;
            }
            out.resize(out.size() - pad);
            return out;
        }

        st = ::BCryptDecrypt(kh_h.get(), pb_input, cb_input, &auth, iv.data(),
                             static_cast<ULONG>(iv.size()), nullptr, 0, &cb_result, 0);
        if (st < 0) return std::nullopt;
        out.resize(cb_result);
        st = ::BCryptDecrypt(kh_h.get(), pb_input, cb_input, &auth, iv.data(),
                             static_cast<ULONG>(iv.size()), out.data(),
                             static_cast<ULONG>(out.size()), &cb_result, 0);
        if (st < 0) return std::nullopt;   // 认证失败（tag 不匹配）
        out.resize(cb_result);
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

// 便捷版：内部自动生成 IV，IV 前置在返回数据里
inline bytes encrypt_with_random_iv(cipher_mode mode,
                                    std::span<const std::uint8_t> plaintext,
                                    const bytes& key) {
    cipher_key ck;
    ck.key = key;
    ck.iv = random_bytes(mode == cipher_mode::gcm ? 12 : 16);
    auto ct = encrypt(ck, mode, plaintext);

    bytes out;
    out.reserve(ck.iv.size() + ct.size());
    out.insert(out.end(), ck.iv.begin(), ck.iv.end());
    out.insert(out.end(), ct.begin(), ct.end());
    return out;
}

inline std::optional<bytes> decrypt_with_prefixed_iv(cipher_mode mode,
                                                       std::span<const std::uint8_t> data,
                                                       const bytes& key) {
    const std::size_t iv_len = mode == cipher_mode::gcm ? 12 : 16;
    if (data.size() < iv_len) return std::nullopt;

    cipher_key ck;
    ck.key = key;
    ck.iv.assign(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(iv_len));

    return decrypt(ck, mode, data.subspan(iv_len));
}

// ------------------------------------------------------------------
// 密钥派生
// ------------------------------------------------------------------

// PBKDF2-HMAC-SHA256
inline bytes pbkdf2_sha256(std::string_view password, std::span<const std::uint8_t> salt,
                           std::uint32_t iterations, std::size_t key_length) {
    if (iterations == 0) throw std::invalid_argument("pbkdf2: iterations must be > 0");
    if (key_length == 0) return {};

    // 关键：PBKDF2 的 PRF 必须是 HMAC 变体，
    // 用普通 SHA256 provider 会返回 STATUS_INVALID_BUFFER_SIZE (0xC0000008)
    auto prf = detail::open_alg(BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG);

    bytes derived(key_length);
    NTSTATUS st = ::BCryptDeriveKeyPBKDF2(
        prf.get(),
        const_cast<PUCHAR>(reinterpret_cast<const unsigned char*>(password.data())),
        static_cast<ULONG>(password.size()),
        const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()),
        iterations,
        derived.data(), static_cast<ULONG>(derived.size()), 0);
    if (st < 0) throw_ntstatus(st, "BCryptDeriveKeyPBKDF2");
    return derived;
}

// ------------------------------------------------------------------
// DPAPI 密钥存储（用户级 / 机器级）
// ------------------------------------------------------------------

// 加密数据，仅当前用户可解密（CRYPTPROTECT_LOCAL_MACHINE 未设）
inline std::optional<bytes> dpapi_protect(std::span<const std::uint8_t> data,
                                          std::string_view description = {},
                                          std::span<const std::uint8_t> entropy = {}) {
    const auto blob = detail::make_blob(data);
    const auto ent = detail::make_blob(entropy);
    std::wstring wdescr;
    if (!description.empty()) {
        wdescr.resize(description.size());
        ::MultiByteToWideChar(CP_UTF8, 0, description.data(),
                              static_cast<int>(description.size()), wdescr.data(),
                              static_cast<int>(wdescr.size()));
    }
    return detail::dpapi_impl(&blob, &ent, wdescr.empty() ? nullptr : wdescr.c_str(),
                              CRYPTPROTECT_UI_FORBIDDEN, true);
}

// 解密
inline std::optional<bytes> dpapi_unprotect(std::span<const std::uint8_t> data,
                                            std::span<const std::uint8_t> entropy = {}) {
    const auto blob = detail::make_blob(data);
    const auto ent = detail::make_blob(entropy);
    return detail::dpapi_impl(&blob, &ent, nullptr, CRYPTPROTECT_UI_FORBIDDEN, false);
}

// 机器级：任何用户都能解密，但需要管理员权限解密
inline std::optional<bytes> dpapi_protect_machine(std::span<const std::uint8_t> data,
                                                  std::span<const std::uint8_t> entropy = {}) {
    const auto blob = detail::make_blob(data);
    const auto ent = detail::make_blob(entropy);
    return detail::dpapi_impl(&blob, &ent, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN | CRYPTPROTECT_LOCAL_MACHINE, true);
}

inline std::optional<bytes> dpapi_unprotect_machine(std::span<const std::uint8_t> data,
                                                    std::span<const std::uint8_t> entropy = {}) {
    const auto blob = detail::make_blob(data);
    const auto ent = detail::make_blob(entropy);
    return detail::dpapi_impl(&blob, &ent, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN | CRYPTPROTECT_LOCAL_MACHINE, false);
}

// ------------------------------------------------------------------
// 非对称（RSA）
// ------------------------------------------------------------------

// 生成 RSA 密钥对（导出为 PKCS#1 DER，PKCS#8 SPKI PEM 需第三方，这里给 DER）
struct rsa_key_pair {
    bytes private_key;   // PKCS#1 DER
    bytes public_key;    // PKCS#1 DER
};

inline std::optional<rsa_key_pair> generate_rsa_keypair(std::size_t key_bits = 2048) {
    auto algo = detail::open_alg(BCRYPT_RSA_ALGORITHM);

    BCRYPT_KEY_HANDLE kh = nullptr;
    NTSTATUS st = ::BCryptGenerateKeyPair(algo.get(), &kh, static_cast<ULONG>(key_bits), 0);
    if (st < 0) return std::nullopt;
    key_handle kh_h(kh);

    // 关键：RSA 密钥必须 finalize 之后才能导出/使用，
    // 否则 BCryptExportKey / BCryptSignHash 返回 STATUS_INVALID_BUFFER_SIZE
    st = ::BCryptFinalizeKeyPair(kh_h.get(), 0);
    if (st < 0) return std::nullopt;

    // 导出私钥（PKCS#1 DER）
    ULONG priv_len = 0;
    st = bcapi::export_key(kh_h.get(), nullptr, BCRYPT_RSAPRIVATE_BLOB, nullptr, 0, &priv_len);
    if (st < 0 || priv_len == 0) return std::nullopt;
    bytes priv(priv_len);
    st = bcapi::export_key(kh_h.get(), nullptr, BCRYPT_RSAPRIVATE_BLOB,
                           priv.data(), static_cast<ULONG>(priv.size()), &priv_len);
    if (st < 0) return std::nullopt;
    priv.resize(priv_len);

    // 导出公钥（PKCS#1 DER）
    // 注意：不能用 hExportKey 句柄的方式（在本机返回 STATUS_INVALID_PARAMETER），
    // 直接从私钥句柄导出公钥 blob。
    ULONG pub_len = 0;
    st = bcapi::export_key(kh_h.get(), nullptr, BCRYPT_RSAPUBLIC_BLOB, nullptr, 0, &pub_len);
    if (st < 0 || pub_len == 0) return std::nullopt;
    bytes pubbytes(pub_len);
    st = bcapi::export_key(kh_h.get(), nullptr, BCRYPT_RSAPUBLIC_BLOB,
                           pubbytes.data(), static_cast<ULONG>(pubbytes.size()), &pub_len);
    if (st < 0) return std::nullopt;
    pubbytes.resize(pub_len);

    return rsa_key_pair{std::move(priv), std::move(pubbytes)};
}

namespace detail {
// 计算 SHA-256 摘要（供 RSA 签名/验签使用）
inline bytes sha256_digest(std::span<const std::uint8_t> data) {
    return hash(hash_alg::sha256, data);
}
} // namespace detail

// 签名（PKCS#1 v1.5 + SHA-256）
inline std::optional<bytes> rsa_sign_pkcs1_sha256(std::span<const std::uint8_t> private_key_der,
                                                  std::span<const std::uint8_t> data) {
    try {
        auto algo = detail::open_alg(BCRYPT_RSA_ALGORITHM);

        BCRYPT_KEY_HANDLE kh = nullptr;
        NTSTATUS st = ::BCryptImportKeyPair(algo.get(), nullptr, BCRYPT_RSAPRIVATE_BLOB,
                                            &kh, const_cast<PUCHAR>(private_key_der.data()),
                                            static_cast<ULONG>(private_key_der.size()), 0);
        if (st < 0) throw_ntstatus(st, "BCryptImportKeyPair(priv)");
        key_handle kh_h(kh);

        // BCryptSignHash 需要传入已计算好的摘要，而不是原始数据
        const bytes digest = detail::sha256_digest(data);

        // pszAlgId 置 NULL + BCRYPT_PAD_PKCS1 flag，指定使用 PKCS#1 v1.5 填充
        BCRYPT_PKCS1_PADDING_INFO pad{};
        pad.pszAlgId = nullptr;

        ULONG sig_len = 0;
        st = ::BCryptSignHash(kh_h.get(), &pad, const_cast<PUCHAR>(digest.data()),
                              static_cast<ULONG>(digest.size()), nullptr, 0,
                              &sig_len, BCRYPT_PAD_PKCS1);
        if (st < 0) throw_ntstatus(st, "BCryptSignHash(size)");
        if (sig_len == 0) return std::nullopt;

        bytes sig(sig_len);
        st = ::BCryptSignHash(kh_h.get(), &pad, const_cast<PUCHAR>(digest.data()),
                              static_cast<ULONG>(digest.size()), sig.data(),
                              static_cast<ULONG>(sig.size()), &sig_len, BCRYPT_PAD_PKCS1);
        if (st < 0) throw_ntstatus(st, "BCryptSignHash");
        sig.resize(sig_len);
        return sig;
    } catch (...) {
        return std::nullopt;
    }
}

// 验签
inline bool rsa_verify_pkcs1_sha256(std::span<const std::uint8_t> public_key_der,
                                    std::span<const std::uint8_t> data,
                                    std::span<const std::uint8_t> signature) {
    try {
        auto algo = detail::open_alg(BCRYPT_RSA_ALGORITHM);

        BCRYPT_KEY_HANDLE kh = nullptr;
        NTSTATUS st = ::BCryptImportKeyPair(algo.get(), nullptr, BCRYPT_RSAPUBLIC_BLOB,
                                            &kh, const_cast<PUCHAR>(public_key_der.data()),
                                            static_cast<ULONG>(public_key_der.size()), 0);
        if (st < 0) return false;
        key_handle kh_h(kh);

        const bytes digest = detail::sha256_digest(data);

        BCRYPT_PKCS1_PADDING_INFO pad{};
        pad.pszAlgId = nullptr;

        st = ::BCryptVerifySignature(kh_h.get(), &pad, const_cast<PUCHAR>(digest.data()),
                                     static_cast<ULONG>(digest.size()),
                                     const_cast<PUCHAR>(signature.data()),
                                     static_cast<ULONG>(signature.size()), BCRYPT_PAD_PKCS1);
        return st >= 0;
    } catch (...) {
        return false;
    }
}

// RSA-OAEP 加解密
inline std::optional<bytes> rsa_encrypt_oaep(std::span<const std::uint8_t> public_key_der,
                                              std::span<const std::uint8_t> plaintext) {
    try {
        auto algo = detail::open_alg(BCRYPT_RSA_ALGORITHM);

        BCRYPT_KEY_HANDLE kh = nullptr;
        NTSTATUS st = ::BCryptImportKeyPair(algo.get(), nullptr, BCRYPT_RSAPUBLIC_BLOB,
                                            &kh, const_cast<PUCHAR>(public_key_der.data()),
                                            static_cast<ULONG>(public_key_der.size()), 0);
        if (st < 0) throw_ntstatus(st, "BCryptImportKeyPair(pub)");
        key_handle kh_h(kh);

        BCRYPT_OAEP_PADDING_INFO pad{};
        pad.pszAlgId = BCRYPT_SHA256_ALGORITHM;
        pad.pbLabel = nullptr;
        pad.cbLabel = 0;

        ULONG cb_result = 0;
        st = ::BCryptEncrypt(kh_h.get(), const_cast<PUCHAR>(plaintext.data()),
                             static_cast<ULONG>(plaintext.size()), &pad, nullptr, 0,
                             nullptr, 0, &cb_result, BCRYPT_PAD_OAEP);
        if (st < 0) throw_ntstatus(st, "BCryptEncrypt(OAEP size)");

        bytes out(cb_result);
        st = ::BCryptEncrypt(kh_h.get(), const_cast<PUCHAR>(plaintext.data()),
                             static_cast<ULONG>(plaintext.size()), &pad, nullptr, 0,
                             out.data(), static_cast<ULONG>(out.size()), &cb_result,
                             BCRYPT_PAD_OAEP);
        if (st < 0) throw_ntstatus(st, "BCryptEncrypt(OAEP)");
        out.resize(cb_result);
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

inline std::optional<bytes> rsa_decrypt_oaep(std::span<const std::uint8_t> private_key_der,
                                              std::span<const std::uint8_t> ciphertext) {
    try {
        auto algo = detail::open_alg(BCRYPT_RSA_ALGORITHM);

        BCRYPT_KEY_HANDLE kh = nullptr;
        NTSTATUS st = ::BCryptImportKeyPair(algo.get(), nullptr, BCRYPT_RSAPRIVATE_BLOB,
                                            &kh, const_cast<PUCHAR>(private_key_der.data()),
                                            static_cast<ULONG>(private_key_der.size()), 0);
        if (st < 0) throw_ntstatus(st, "BCryptImportKeyPair(priv)");
        key_handle kh_h(kh);

        BCRYPT_OAEP_PADDING_INFO pad{};
        pad.pszAlgId = BCRYPT_SHA256_ALGORITHM;
        pad.pbLabel = nullptr;
        pad.cbLabel = 0;

        ULONG cb_result = 0;
        st = ::BCryptDecrypt(kh_h.get(), const_cast<PUCHAR>(ciphertext.data()),
                             static_cast<ULONG>(ciphertext.size()), &pad, nullptr, 0,
                             nullptr, 0, &cb_result, BCRYPT_PAD_OAEP);
        if (st < 0) throw_ntstatus(st, "BCryptDecrypt(OAEP size)");

        bytes out(cb_result);
        st = ::BCryptDecrypt(kh_h.get(), const_cast<PUCHAR>(ciphertext.data()),
                             static_cast<ULONG>(ciphertext.size()), &pad, nullptr, 0,
                             out.data(), static_cast<ULONG>(out.size()), &cb_result,
                             BCRYPT_PAD_OAEP);
        if (st < 0) throw_ntstatus(st, "BCryptDecrypt(OAEP)");
        out.resize(cb_result);
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace utils::crypto
