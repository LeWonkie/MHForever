#pragma once

namespace hall {
// --extended-halls: the Gathering Halls for more than 4 hunters (the hub, with figurants) are the 24 halls of a room
// with this code (docs/14-rooms-and-friends.md section 3). The game of a player without the option never lists or joins
// them, so the public halls, and PPSSPP and PSP players, never meet the hub.
// It must stay a valid room code (8 Crockford base32 characters): an invalid one is the public halls.
inline constexpr const char *kExtendedHallsRoom = "EXTHA11S";
} // namespace hall
