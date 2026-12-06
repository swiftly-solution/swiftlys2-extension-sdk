#ifndef STEAMCLIENTPUBLIC_H
#define STEAMCLIENTPUBLIC_H

// Minimal layout-exact mock of alliedmodders/s2sdk public/steam/steamclientpublic.h for SDK tests.

#if defined(_WIN32) && !defined(__GNUC__)
typedef __int32 int32;
typedef unsigned __int32 uint32;
typedef __int64 int64;
typedef unsigned __int64 uint64;
#else
typedef int int32;
typedef unsigned int uint32;
typedef long long int64;
typedef unsigned long long uint64;
#endif

enum EAuthSessionResponse {
    k_EAuthSessionResponseOK = 0,
    k_EAuthSessionResponseUserNotConnectedToSteam = 1,
    k_EAuthSessionResponseNoLicenseOrExpired = 2,
    k_EAuthSessionResponseVACBanned = 3,
    k_EAuthSessionResponseLoggedInElseWhere = 4,
    k_EAuthSessionResponseVACCheckTimedOut = 5,
    k_EAuthSessionResponseAuthTicketCanceled = 6,
    k_EAuthSessionResponseAuthTicketInvalidAlreadyUsed = 7,
    k_EAuthSessionResponseAuthTicketInvalid = 8,
    k_EAuthSessionResponsePublisherIssuedBan = 9,
    k_EAuthSessionResponseAuthTicketNetworkIdentityFailure = 10,
};

#pragma pack(push, 1)

class CSteamID {
public:
    CSteamID() : m_unAll64Bits(0) {}

    CSteamID(uint64 ulSteamID) : m_unAll64Bits(ulSteamID) {}

    void SetFromUint64(uint64 ulSteamID) { m_unAll64Bits = ulSteamID; }
    void Clear() { m_unAll64Bits = 0; }
    uint64 ConvertToUint64() const { return m_unAll64Bits; }
    bool IsValid() const { return m_unAll64Bits != 0; }

    bool operator==(const CSteamID& other) const { return m_unAll64Bits == other.m_unAll64Bits; }
    bool operator!=(const CSteamID& other) const { return m_unAll64Bits != other.m_unAll64Bits; }

private:
    // Reproduces s2sdk's private uint32/int32 overload trap so LP64 uint64_t casts are verified.
    CSteamID(uint32);
    CSteamID(int32);

    uint64 m_unAll64Bits;
};

#pragma pack(pop)

#endif // STEAMCLIENTPUBLIC_H
