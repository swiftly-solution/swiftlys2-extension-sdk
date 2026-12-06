#ifndef ENTITYHANDLE_H
#define ENTITYHANDLE_H

// Minimal layout-exact mock of alliedmodders/s2sdk public/entityhandle.h for SDK tests.

typedef unsigned int uint32;

#ifndef INVALID_EHANDLE_INDEX
#define INVALID_EHANDLE_INDEX 0xFFFFFFFFu
#endif

class CEntityInstance;

class CEntityHandle {
public:
    CEntityHandle() : m_Index(INVALID_EHANDLE_INDEX) {}
    CEntityHandle(uint32 value) : m_Index(value) {}
    CEntityHandle(int entry, int serial) { Init(entry, serial); }

    void Init(int entry, int serial)
    {
        m_Parts.m_EntityIndex = static_cast<uint32>(entry);
        m_Parts.m_Serial = static_cast<uint32>(serial);
    }

    void Term() { m_Index = INVALID_EHANDLE_INDEX; }
    bool IsValid() const { return m_Index != INVALID_EHANDLE_INDEX; }

    int GetEntryIndex() const
    {
        return IsValid() ? static_cast<int>(m_Parts.m_EntityIndex) : -1;
    }

    int GetSerialNumber() const { return static_cast<int>(m_Parts.m_Serial); }
    uint32 ToInt() const { return m_Index; }

    uint32 ToPackedInt() const
    {
        if (!IsValid())
            return 0xFFFFFFu;
        return static_cast<uint32>(GetEntryIndex()) | ((static_cast<uint32>(GetSerialNumber()) & 0x3FFu) << 14);
    }

    bool operator==(const CEntityHandle& other) const { return m_Index == other.m_Index; }
    bool operator!=(const CEntityHandle& other) const { return m_Index != other.m_Index; }
    bool operator<(const CEntityHandle& other) const { return m_Index < other.m_Index; }

protected:
    union {
        uint32 m_Index;
        struct {
            uint32 m_EntityIndex : 15;
            uint32 m_Serial : 17;
        } m_Parts;
    };
};

typedef CEntityHandle CBaseHandle;

#endif // ENTITYHANDLE_H
