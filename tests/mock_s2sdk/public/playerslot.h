#ifndef PLAYERSLOT_H
#define PLAYERSLOT_H

// Minimal layout-exact mock of alliedmodders/s2sdk public/playerslot.h for SDK tests.

#ifndef ABSOLUTE_PLAYER_LIMIT
#define ABSOLUTE_PLAYER_LIMIT 64
#endif

class CPlayerSlot {
public:
    // Intentionally non-default-constructible and non-constexpr, matching s2sdk.
    CPlayerSlot(int slot) : m_Data(slot) {}

    void Invalidate() { m_Data = -1; }
    bool IsValid() const { return m_Data >= 0 && m_Data < ABSOLUTE_PLAYER_LIMIT; }
    int Get() const { return m_Data; }

    bool operator==(const CPlayerSlot& other) const { return other.m_Data == m_Data; }
    bool operator!=(const CPlayerSlot& other) const { return other.m_Data != m_Data; }

private:
    int m_Data;
};

#endif // PLAYERSLOT_H
