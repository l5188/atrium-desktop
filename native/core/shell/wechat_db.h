// In-memory read-only SQLCipher 4 database reader for WeChat 4.x sessions & contacts.
// Extracts per-database keys from Weixin.exe's read-only WCDB Config.Cipher memory and
// decrypts session.db / contact.db + WAL frames solely in RAM (zero disk writes).
#pragma once

#include "shell/wechat_source.h"

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace atrium {

inline constexpr size_t kWeChatDbPageSize = 4096;
inline constexpr size_t kWeChatDbReserveSize = 80;
inline constexpr size_t kWeChatWalHeaderSize = 32;
inline constexpr size_t kWeChatWalFrameHeaderSize = 24;

struct WeChatDbKeyCandidate {
    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 16> explicitSalt{};
    bool hasExplicitSalt = false;
};

struct WeChatContactPolicy {
    std::wstring displayName;
    bool mutedGroup = false;
    bool officialAccount = false;
};

struct WeChatDbSessionRecord {
    std::wstring username;
    int unread = 0;
    std::wstring summary;
    int64_t lastTimestamp = 0;
    std::wstring lastSender;
    int lastMsgType = 0;
};

struct WeChatAccountDbPaths {
    std::wstring accountDir;
    std::wstring sessionDb;
    std::wstring contactDb;
};

struct WeChatFileStamp {
    uint64_t size = 0;
    uint64_t mtime = 0;
    bool exists = false;
    bool operator==(const WeChatFileStamp&) const = default;
};

std::wstring ExtractPathFromWeChatConfig(std::string_view raw);
std::vector<WeChatDbKeyCandidate> ExtractHexKeyCandidates(std::string_view decoded);
bool VerifySqlCipher4Page1(const uint8_t key32[32], const uint8_t page1[kWeChatDbPageSize], const uint8_t* explicitSalt16 = nullptr);
bool DecryptSqlCipher4Buffer(const std::vector<uint8_t>& rawDb, const uint8_t key32[32], bool plainHeader48, std::vector<uint8_t>& outPlain);
bool MergeEncryptedWalInMemory(std::vector<uint8_t>& plainDb, const std::vector<uint8_t>& rawWal, const uint8_t key32[32], bool plainHeader48);
WeChatRow BuildWeChatDbRow(const WeChatDbSessionRecord& rec, const WeChatContactPolicy* contact);
bool ProcessHasWeixinDll(DWORD pid);
std::vector<WeChatAccountDbPaths> DiscoverWeChatDbAccounts();

class WeChatDbReader {
public:
    enum class PollStatus { NotMainProcess, Unavailable, Ready };

    WeChatDbReader() = default;
    ~WeChatDbReader();
    WeChatDbReader(const WeChatDbReader&) = delete;
    WeChatDbReader& operator=(const WeChatDbReader&) = delete;

    PollStatus Poll(DWORD pid, ULONGLONG nowTick, std::vector<std::pair<std::wstring, WeChatRow>>& outRows);
    void Reset();

private:
    struct DbKey {
        std::array<uint8_t, 32> key{};
        bool plainHeader48 = false;
        bool valid = false;
    };

    bool AttachAndExtractKeys(DWORD pid);
    bool RefreshContacts(ULONGLONG nowTick, bool force);
    bool RefreshSessions(std::vector<std::pair<std::wstring, WeChatRow>>& outRows);
    bool DecryptDbSnapshot(const std::wstring& path, const DbKey& dbKey, bool includeWal, std::vector<uint8_t>& outPlain, WeChatFileStamp& outDbStamp,
                           WeChatFileStamp& outWalStamp) const;

    DWORD attachedPid_ = 0;
    bool mainProcessChecked_ = false;
    bool isMainProcess_ = false;
    bool attached_ = false;
    ULONGLONG nextRetryTick_ = 0;
    ULONGLONG lastContactRefreshTick_ = 0;
    WeChatAccountDbPaths paths_;
    DbKey sessionKey_;
    DbKey contactKey_;
    WeChatFileStamp contactDbStamp_;
    WeChatFileStamp contactWalStamp_;
    WeChatFileStamp sessionDbStamp_;
    WeChatFileStamp sessionWalStamp_;
    std::unordered_map<std::wstring, WeChatContactPolicy> contacts_;
    std::vector<std::pair<std::wstring, WeChatRow>> lastRows_;
};

} // namespace atrium
