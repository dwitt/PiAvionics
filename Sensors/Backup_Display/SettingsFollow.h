// SettingsFollow.h - part of Backup_Display (see VERSION in Backup_Display.ino)
//
// Follows the aircraft settings that the other displays share (SETTINGS.md section 7, Protocol/can_messages.yaml 0x480 to
// 0x497). This display only listens: nothing is set on it, it sends no settings and no summary, so it can never be one of two
// displays that do not match. The rules only: nothing about the screen, the flash or the CAN controller, so they are tested on
// the Mac (EFIS/tests/test_settings_follow.py), against the EFIS's own settings_share.py.
//
//   - The other displays say in turn, one group a second, which version of each group they have, with its checksum (the
//     summary). When it is not the copy kept here, this display asks the one that said it for the group (the request) and
//     gets it in pieces (the data). It is used only when it is complete, its checksum is right and its values are good.
//   - A higher version is taken at once. Any other copy only when nobody has had ours for FOLLOW_OTHER_MS: one display that is
//     behind catches up with the others by itself, but if every display was wiped and set up again they start from version 1.
//   - While two displays do not match, the pilot is asked there which to use. The copy kept here stays until that is done.
//   - The request says that the copy is only looked at (byte 3 is 0): a copy taken here does not count as agreed between the
//     displays that can change it.
// Times are in milliseconds, numbers little endian.
#pragma once
#include <stdint.h>
#include <string.h>

const uint16_t ID_SETTINGS_SUMMARY = 0x480, ID_SETTINGS_DATA = 0x488, ID_SETTINGS_REQUEST = 0x490;   // plus the device
const uint16_t ID_SETTINGS_FIRST = 0x480, ID_SETTINGS_LAST = 0x497;
const uint8_t SETTINGS_DEVICE = 1;                   // this display (0x2C + 1 is its QNH ID too)
const uint8_t SETTINGS_DEVICE_MASK = 7;
const uint8_t SETTINGS_LAYOUT = 1;
const uint8_t SUMMARY_HAS_COPY = 0x01, SUMMARY_DIFFERS = 0x02;
const uint32_t FOLLOW_ASK_AGAIN_MS = 500;            // no answer: ask again
const uint8_t FOLLOW_ASK_TIMES = 3;                  // (then not until the next summary)
const uint32_t FOLLOW_OTHER_MS = 45000;              // longer than three rounds of the summaries (13 groups, one a second)
const uint8_t FOLLOW_MAX_LENGTH = 24, FOLLOW_MAX_GROUPS = 9;

inline int16_t bytesInt16(const uint8_t *b, int i) { return (int16_t)(b[i] | (b[i + 1] << 8)); }
inline uint16_t bytesUint16(const uint8_t *b, int i) { return (uint16_t)(b[i] | (b[i + 1] << 8)); }

// CRC-16 (CCITT, starting at 0xFFFF), as the other displays
inline uint16_t settingsChecksum(const uint8_t *data, int length) {
  uint16_t crc = 0xFFFF;
  for (int i = 0; i < length; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (int bit = 0; bit < 8; bit++) crc = crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1;
  }
  return crc;
}

struct FollowGroup {
  uint8_t number, length;
  bool (*good)(const uint8_t *);                     // the checks of the group's values
  bool has;                                          // a copy from another display, not only the built-in values
  uint16_t version;
  uint8_t data[FOLLOW_MAX_LENGTH];                   // the built-in values until there is a copy
  uint32_t heardAt;                                  // when another display last had this copy
  uint8_t wantDevice;                                // asked this device (0: nobody)...
  uint16_t wantVersion, wantChecksum;                // ...for this copy
  uint32_t wantAt;
  uint8_t wantTimes;
  uint32_t pieces;                                   // a bit for each piece received
  uint8_t received[FOLLOW_MAX_LENGTH];
};

class SettingsFollow {
public:
  typedef void (*Sender)(uint16_t id, const uint8_t *b);
  FollowGroup groups[FOLLOW_MAX_GROUPS] = {};
  int count = 0;
  bool changed = false;                              // new values: to be used and saved (the sketch clears it)

  SettingsFollow(Sender send) : send(send) {}

  void add(uint8_t number, uint8_t length, const uint8_t *builtIn, bool (*good)(const uint8_t *)) {
    FollowGroup &g = groups[count++];
    g = {};
    g.number = number;
    g.length = length;
    g.good = good;
    memcpy(g.data, builtIn, length);
  }

  const FollowGroup *find(uint8_t number) const {
    for (int i = 0; i < count; i++) if (groups[i].number == number) return &groups[i];
    return NULL;
  }

  // The copies as bytes for the flash: for each group whether there is one, its version (2) and its values
  int packedLength() const {
    int length = 0;
    for (int i = 0; i < count; i++) length += 3 + groups[i].length;
    return length;
  }
  void pack(uint8_t *b) const {
    for (int i = 0; i < count; i++) {
      const FollowGroup &g = groups[i];
      *b++ = g.has;
      *b++ = g.version & 0xFF;
      *b++ = g.version >> 8;
      memcpy(b, g.data, g.length);
      b += g.length;
    }
  }
  void unpack(const uint8_t *b) {
    for (int i = 0; i < count; i++) {
      FollowGroup &g = groups[i];
      if (b[0] == 1 && g.good(b + 3)) {
        g.has = true;
        g.version = bytesUint16(b, 1);
        memcpy(g.data, b + 3, g.length);
      }
      b += 3 + g.length;
    }
  }

  // A frame from 0x480 to 0x497
  void heard(uint16_t id, const uint8_t *b, uint32_t now) {
    const uint8_t from = id & SETTINGS_DEVICE_MASK;
    const uint16_t kind = id & ~SETTINGS_DEVICE_MASK;
    if (from == SETTINGS_DEVICE || from == 0) return;
    for (int i = 0; i < count; i++) {
      if (groups[i].number != b[0]) continue;
      if (kind == ID_SETTINGS_SUMMARY) summaryHeard(groups[i], from, b, now);
      else if (kind == ID_SETTINGS_DATA) pieceHeard(groups[i], from, b, now);
    }
  }

  // Often: ask again when there was no answer
  void service(uint32_t now) {
    for (int i = 0; i < count; i++) {
      FollowGroup &g = groups[i];
      if (g.wantDevice == 0 || now - g.wantAt < FOLLOW_ASK_AGAIN_MS) continue;
      if (g.wantTimes >= FOLLOW_ASK_TIMES) g.wantDevice = 0;
      else request(g, now);
    }
  }

  bool asking() const {
    for (int i = 0; i < count; i++) if (groups[i].wantDevice != 0) return true;
    return false;
  }

private:
  Sender send;

  void summaryHeard(FollowGroup &g, uint8_t from, const uint8_t *b, uint32_t now) {
    if (!(b[7] & SUMMARY_HAS_COPY)) return;          // it has only its built-in values
    const uint16_t version = bytesUint16(b, 1), checksum = bytesUint16(b, 5);
    if (g.has) {
      if (checksum == settingsChecksum(g.data, g.length)) {
        g.version = version;
        g.heardAt = now;
        return;
      }
      if (b[7] & SUMMARY_DIFFERS) return;
      if (version <= g.version && now - g.heardAt < FOLLOW_OTHER_MS) return;
    }
    if (g.wantDevice != 0 && g.wantVersion == version && g.wantChecksum == checksum) return;    // already asked
    g.wantDevice = from;
    g.wantVersion = version;
    g.wantChecksum = checksum;
    g.wantTimes = 0;
    request(g, now);
  }

  void request(FollowGroup &g, uint32_t now) {
    g.wantAt = now;
    g.wantTimes++;
    g.pieces = 0;
    const uint16_t wanted = 1u << g.number;
    const uint8_t b[8] = { (uint8_t)(wanted & 0xFF), (uint8_t)(wanted >> 8), g.wantDevice, 0,
                           (uint8_t)(g.wantVersion & 0xFF), (uint8_t)(g.wantVersion >> 8), 0, 0 };
    send(ID_SETTINGS_REQUEST + SETTINGS_DEVICE, b);
  }

  void pieceHeard(FollowGroup &g, uint8_t from, const uint8_t *b, uint32_t now) {
    if (g.wantDevice != from) return;
    const int last = (g.length + 5) / 6;             // the number of its last piece
    if (b[1] == 0) {
      g.pieces = (bytesUint16(b, 2) == g.wantVersion && b[4] == g.length && bytesUint16(b, 5) == g.wantChecksum &&
                  b[7] == SETTINGS_LAYOUT) ? 1 : 0;
      return;
    }
    if (!(g.pieces & 1) || b[1] > last) return;
    for (int i = 0; i < 6 && (b[1] - 1) * 6 + i < g.length; i++) g.received[(b[1] - 1) * 6 + i] = b[2 + i];
    g.pieces |= 1UL << b[1];
    if (g.pieces != (2UL << last) - 1) return;
    g.wantDevice = 0;
    if (settingsChecksum(g.received, g.length) != g.wantChecksum || !g.good(g.received)) return;
    memcpy(g.data, g.received, g.length);
    g.version = g.wantVersion;
    g.has = true;
    g.heardAt = now;
    changed = true;
  }
};
